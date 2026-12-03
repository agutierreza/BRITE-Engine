// Skeletal animation (ModelPose.hpp): a skinned model's bones and clips, and the pose a draw puts it in.
//
// Every case loads a tiny rigged glTF the test writes itself -- two bones and six vertices, every number chosen so the
// posed geometry can be worked by hand -- under a hidden window, and reads the posed geometry back
// (ReadPosedModelMeshes) or draws it and reads the pixels.
//
// THE ARM
//
//   bone 0 "root"  no parent;   rest translation (0, 0.5, 0) -- placed at (0, 0.5, 0)
//   bone 1 "tip"   parent root; rest translation (0, 0.5, 0) -- placed at (0, 0.5, 0) + (0, 0.5, 0) = (0, 1, 0)
//
//   The file's inverse bind matrices are the inverses of those placements, translations by (0, -0.5, 0) and
//   (0, -1, 0), so the six vertices below are drawn where they are written when the bones are at rest. Root's rest
//   is NOT where it is placed only because its parent is the model; tip's rest (0, 0.5, 0) differs from its
//   placement (0, 1, 0), which tells a rest relative to the parent from a placement.
//
//   v0 (-0.5, 0)  v1 (0.5, 0)   root alone, weight 1
//   v2 ( 0.5, 1)  v3 (-0.5, 1)  root 0.5 and tip 0.5
//   v4 ( 0.5, 2)  v5 (-0.5, 2)  tip alone, weight 1
//
//   all at z = 0, normals +z, triangles 0 1 2, 0 2 3 (the lower square) and 3 2 4, 3 4 5 (the upper one).
//
//   A vertex goes wherever each of its bones takes it, weighted: a bone that moves from its rest placement P to a
//   placement Q, with no rotation, takes a vertex v to v - P + Q, a move of Q - P. A vertex of weight 0.5 on each of
//   two bones moves by the average of their two moves.
//
// THE CLIPS, each one channel of two keyframes, at 0 s and at 1 s, linear. raylib samples a glTF clip at 60
// keyframes a second (61 keyframes over 1 s), so each lasts exactly 1 s and t seconds is keyframe 60 t.
//
//   clip 0 "slide"  tip's translation  (0, 0.5, 0) at 0 s  ->  (1, 0.5, 0) at 1 s: the tip moves right 1 a second
//   clip 1 "lift"   root's translation (0, 0.5, 0) at 0 s  ->  (0, 1.5, 0) at 1 s: the whole arm rises 1 a second
//
// A bone a clip does not move keeps its rest. (Two keyframes a channel also keep the clip's last keyframe exact on a
// raylib whose sampler, at exactly the last keyframe's time, falls back to the channel's first interval: with one
// interval, that interval is the last.)
//
// A posed draw is skinned in the lit shader and in the sun shadows' depth pass (GPU SKINNING, RaylibRenderBackend.hpp),
// so every case that draws a posed arm and reads its pixels proves the shaders' skinning against geometry worked by
// hand; the read-back (ReadPosedModelMeshes) still skins on the CPU. The cases at the end hold the two skinners to each
// other, in the lit draw and in every cascade of the shadows, and the bone cap.
//
// Beside each case is the mutation that turns it red, and each was run once.

#include <Backends/MeshData.hpp>
#include <Backends/ModelPose.hpp>
#include <Backends/Raylib/RaylibRenderBackend.hpp>
#include <Backends/RenderPass.hpp>
#include <gtest/gtest.h>

#include "ScratchFolder.hpp"

#include <raylib.h>
#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#if __has_include(<Content/ContentRoot.hpp>)
#include <Backends/Raylib/RaylibContentLoads.hpp>
#include <Content/ContentRoot.hpp>
#define BRITE_TEST_HAS_CONTENT 1
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using BRITE::Backends::Raylib::RaylibRenderBackend;

namespace {

constexpr int SIZE = 64;
constexpr float EPSILON = 1e-5f;
constexpr float SIN_45 = 0.70710678f; // a quarter turn about +z is the quaternion (0, 0, sin 45, cos 45)

// ---------------------------------------------------------------------------
// A glTF writer for a skinned model: one mesh with its skin, a chain of joints, and clips of one translation channel.
// ---------------------------------------------------------------------------

struct Joint {
    std::string Name;
    int Parent = -1;
    float Translation[3] = {0.0f, 0.0f, 0.0f};
};

struct Channel {
    int Joint = 0;
    float From[3];
    float To[3];
};

struct Clip {
    std::string Name;
    std::vector<Channel> Channels; // each from 0 s to 1 s
};

template <typename T> void Append(std::vector<unsigned char>& bin, const T& value) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(&value);
    bin.insert(bin.end(), bytes, bytes + sizeof(T));
}

std::string Floats(const float* values, int count) {
    std::string out = "[";
    for (int i = 0; i < count; ++i) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%s%.9g", i ? "," : "", values[i]);
        out += buf;
    }
    return out + "]";
}

// The arm's mesh, bound to joints 0 and 1 as the header says -- or to `firstJoint` and the one after it -- on any chain
// of joints, every vertex's normal +z or the one given.
std::string WriteSkinnedGltf(const BRITE::Test::ScratchFolder& folder, const std::string& name,
                             const std::vector<Joint>& joints, const std::vector<Clip>& clips,
                             unsigned char firstJoint = 0, BRITE::Vector3 normalOfAll = {0.0f, 0.0f, 1.0f}) {
    std::vector<unsigned char> bin;
    std::string views, accessors;
    int index = 0;
    auto addView = [&](std::size_t offset, int count, int componentType, const char* type) {
        char buf[256];
        std::snprintf(buf, sizeof(buf), "%s{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu}",
                      views.empty() ? "" : ",", offset, bin.size() - offset);
        views += buf;
        std::snprintf(buf, sizeof(buf), "%s{\"bufferView\":%d,\"componentType\":%d,\"count\":%d,\"type\":\"%s\"}",
                      accessors.empty() ? "" : ",", index, componentType, count, type);
        accessors += buf;
        while (bin.size() % 4)
            bin.push_back(0);
        return index++;
    };

    const float positions[6][3] = {{-0.5f, 0, 0}, {0.5f, 0, 0}, {0.5f, 1, 0},
                                   {-0.5f, 1, 0}, {0.5f, 2, 0}, {-0.5f, 2, 0}};
    const unsigned char root = firstJoint;
    const unsigned char tip = static_cast<unsigned char>(firstJoint + 1);
    const unsigned char jointsOf[6][4] = {{root, 0, 0, 0},   {root, 0, 0, 0}, {root, tip, 0, 0},
                                          {root, tip, 0, 0}, {tip, 0, 0, 0},  {tip, 0, 0, 0}};
    const float weightsOf[6][4] = {{1, 0, 0, 0},       {1, 0, 0, 0}, {0.5f, 0.5f, 0, 0},
                                   {0.5f, 0.5f, 0, 0}, {1, 0, 0, 0}, {1, 0, 0, 0}};
    const unsigned short triangles[12] = {0, 1, 2, 0, 2, 3, 3, 2, 4, 3, 4, 5};

    std::size_t start = bin.size();
    for (const auto& p : positions)
        for (float f : p)
            Append(bin, f);
    const int position = addView(start, 6, 5126, "VEC3");
    start = bin.size();
    for (int v = 0; v < 6; ++v) {
        Append(bin, normalOfAll.x);
        Append(bin, normalOfAll.y);
        Append(bin, normalOfAll.z);
    }
    const int normal = addView(start, 6, 5126, "VEC3");
    start = bin.size();
    for (const auto& j : jointsOf)
        for (unsigned char b : j)
            Append(bin, b);
    const int jointAttribute = addView(start, 6, 5121, "VEC4");
    start = bin.size();
    for (const auto& w : weightsOf)
        for (float f : w)
            Append(bin, f);
    const int weight = addView(start, 6, 5126, "VEC4");
    start = bin.size();
    for (unsigned short i : triangles)
        Append(bin, i);
    const int indices = addView(start, 12, 5123, "SCALAR");

    // Each joint's inverse bind matrix: the inverse of its placement, a translation by minus the sum of its chain's
    // translations (no joint here rotates or scales at rest). Column-major, as glTF stores a matrix.
    start = bin.size();
    for (std::size_t j = 0; j < joints.size(); ++j) {
        float placed[3] = {0, 0, 0};
        for (int at = static_cast<int>(j); at >= 0; at = joints[static_cast<std::size_t>(at)].Parent)
            for (int c = 0; c < 3; ++c)
                placed[c] += joints[static_cast<std::size_t>(at)].Translation[c];
        const float matrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -placed[0], -placed[1], -placed[2], 1};
        for (float f : matrix)
            Append(bin, f);
    }
    const int inverseBind = addView(start, static_cast<int>(joints.size()), 5126, "MAT4");

    std::string animations;
    for (const Clip& clip : clips) {
        std::string samplers, channels;
        for (const Channel& channel : clip.Channels) {
            start = bin.size();
            Append(bin, 0.0f);
            Append(bin, 1.0f);
            const int input = addView(start, 2, 5126, "SCALAR");
            start = bin.size();
            for (float f : channel.From)
                Append(bin, f);
            for (float f : channel.To)
                Append(bin, f);
            const int output = addView(start, 2, 5126, "VEC3");
            const int sampler = static_cast<int>(std::count(samplers.begin(), samplers.end(), '{'));
            samplers += (samplers.empty() ? "" : ",") + std::string("{\"input\":") + std::to_string(input) +
                        ",\"output\":" + std::to_string(output) + ",\"interpolation\":\"LINEAR\"}";
            channels += (channels.empty() ? "" : ",") + std::string("{\"sampler\":") + std::to_string(sampler) +
                        ",\"target\":{\"node\":" + std::to_string(channel.Joint) + ",\"path\":\"translation\"}}";
        }
        animations += (animations.empty() ? "" : ",") + std::string("{\"name\":\"") + clip.Name + "\",\"samplers\":[" +
                      samplers + "],\"channels\":[" + channels + "]}";
    }

    // Nodes: the joints first, by index, then the mesh's own node at the identity.
    std::string nodes, roots, jointList;
    for (std::size_t j = 0; j < joints.size(); ++j) {
        std::string children;
        for (std::size_t k = 0; k < joints.size(); ++k)
            if (joints[k].Parent == static_cast<int>(j))
                children += (children.empty() ? "" : ",") + std::to_string(k);
        nodes += (nodes.empty() ? "" : ",") + std::string("{\"name\":\"") + joints[j].Name +
                 "\",\"translation\":" + Floats(joints[j].Translation, 3) +
                 (children.empty() ? "" : ",\"children\":[" + children + "]") + "}";
        if (joints[j].Parent < 0)
            roots += (roots.empty() ? "" : ",") + std::to_string(j);
        jointList += (jointList.empty() ? "" : ",") + std::to_string(j);
    }
    const std::string meshNode = std::to_string(joints.size());
    nodes += ",{\"name\":\"body\",\"mesh\":0,\"skin\":0}";
    roots += "," + meshNode;

    std::string json =
        "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[" + roots + "]}],\"nodes\":[" + nodes +
        "],\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":" + std::to_string(position) +
        ",\"NORMAL\":" + std::to_string(normal) + ",\"JOINTS_0\":" + std::to_string(jointAttribute) +
        ",\"WEIGHTS_0\":" + std::to_string(weight) + "},\"indices\":" + std::to_string(indices) +
        "}]}],\"skins\":[{\"joints\":[" + jointList + "],\"inverseBindMatrices\":" + std::to_string(inverseBind) +
        "}],\"accessors\":[" + accessors + "],\"bufferViews\":[" + views + "],\"buffers\":[{\"uri\":\"" + name +
        ".bin\",\"byteLength\":" + std::to_string(bin.size()) + "}]";
    if (!animations.empty())
        json += ",\"animations\":[" + animations + "]";
    json += "}";

    folder.Write(name + ".bin", std::string(reinterpret_cast<const char*>(bin.data()), bin.size()));
    return folder.Write(name + ".gltf", json).string();
}

std::vector<Joint> ArmJoints() {
    return {{"root", -1, {0.0f, 0.5f, 0.0f}}, {"tip", 0, {0.0f, 0.5f, 0.0f}}};
}

std::vector<Clip> ArmClips() {
    return {{"slide", {{1, {0.0f, 0.5f, 0.0f}, {1.0f, 0.5f, 0.0f}}}},
            {"lift", {{0, {0.0f, 0.5f, 0.0f}, {0.0f, 1.5f, 0.0f}}}}};
}

constexpr int SLIDE = 0;
constexpr int LIFT = 1;

void ExpectAt(const BRITE::Vector3& actual, float x, float y, const std::string& what) {
    EXPECT_NEAR(actual.x, x, EPSILON) << what;
    EXPECT_NEAR(actual.y, y, EPSILON) << what;
    EXPECT_NEAR(actual.z, 0.0f, EPSILON) << what;
}

BRITE::Quaternion QuarterTurnAboutZ() {
    return {0.0f, 0.0f, SIN_45, SIN_45};
}

class SkeletalAnimationTest : public ::testing::Test {
  protected:
    static void SetUpTestSuite() {
        ::SetTraceLogLevel(LOG_WARNING);
        ::SetConfigFlags(FLAG_WINDOW_HIDDEN);
        ::InitWindow(SIZE, SIZE, "BRITE skeletal animation tests");
    }
    static void TearDownTestSuite() {
        ::CloseWindow();
    }
    void TearDown() override {
        for (const BRITE::ModelHandle model : m_models)
            m_backend.UnloadModel(model);
    }

    BRITE::ModelHandle Arm() {
        const BRITE::ModelHandle model =
            m_backend.LoadModel(WriteSkinnedGltf(m_folder, "arm", ArmJoints(), ArmClips()).c_str());
        EXPECT_NE(model, BRITE::NullModelHandle);
        m_models.push_back(model);
        return model;
    }

    // The arm's six vertices under a pose, read back.
    std::vector<BRITE::Vector3> Posed(BRITE::ModelHandle model, const BRITE::ModelPose& pose) {
        std::vector<BRITE::MeshData> meshes;
        EXPECT_TRUE(m_backend.ReadPosedModelMeshes(model, pose, meshes));
        if (meshes.size() != 1 || meshes[0].Positions.size() != 6) {
            ADD_FAILURE() << "the arm reads back as one mesh of six vertices";
            return std::vector<BRITE::Vector3>(6, BRITE::Vector3{1e9f, 1e9f, 1e9f});
        }
        return meshes[0].Positions;
    }

    // THE PICTURE: the camera at (0.25, 1, 5) looks down -z at (0.25, 1, 0), +y up, orthographic and 8 world units
    // across, so world x -3.75..4.25 and y -3..5 map onto 64 pixels, 8 a unit: column (x + 3.75) * 8, row (5 - y) * 8
    // from the top. Every draw is unlit white over a black clear.
    std::vector<BRITE::Color> Picture(const std::vector<BRITE::ModelDrawCommand>& draws,
                                      const std::vector<BRITE::Light>& lights = {},
                                      RaylibRenderBackend* drawnBy = nullptr) {
        RaylibRenderBackend& backend = drawnBy != nullptr ? *drawnBy : m_backend;
        BRITE::Camera3D camera{
            {0.25f, 1.0f, 5.0f}, {0.25f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 8.0f, BRITE::CameraProjection::Orthographic};
        const BRITE::TextureHandle target = backend.LoadRenderTexture(SIZE, SIZE);
        BRITE::RenderPass pass;
        pass.TargetFramebuffer = target;
        pass.ClearColor = {0, 0, 0, 255};
        pass.Camera3DPtr = &camera;
        pass.ModelCommands = draws;
        pass.Lights = lights;
        backend.SubmitRenderPass(pass);
        int width = 0, height = 0;
        std::vector<BRITE::Color> pixels;
        EXPECT_TRUE(backend.ReadRenderTexture(target, width, height, pixels));
        EXPECT_EQ(width * height, SIZE * SIZE);
        backend.UnloadRenderTexture(target);
        return pixels;
    }

    static BRITE::ModelDrawCommand Draw(BRITE::ModelHandle model, float x, BRITE::ModelPose pose = {},
                                        unsigned char alpha = 255) {
        BRITE::ModelDrawCommand draw;
        draw.Model = model;
        draw.Material.Unlit = true;
        draw.Material.AlbedoTint = {255, 255, 255, alpha};
        draw.Position = {x, 0.0f, 0.0f};
        draw.Rotation = {0.0f, 0.0f, 0.0f, 1.0f};
        draw.Scale = {1.0f, 1.0f, 1.0f};
        draw.Pose = std::move(pose);
        return draw;
    }

    // Whether the pixel under world (x, y) is drawn: white, or at least `least` in every channel.
    static bool Drawn(const std::vector<BRITE::Color>& pixels, float x, float y, int least = 200) {
        const int column = static_cast<int>(std::floor((x + 3.75f) * 8.0f));
        const int row = static_cast<int>(std::floor((5.0f - y) * 8.0f));
        const BRITE::Color c = pixels.at(static_cast<std::size_t>(row * SIZE + column));
        return c.r > least && c.g > least && c.b > least;
    }

    RaylibRenderBackend m_backend;
    BRITE::Test::ScratchFolder m_folder{"skeletal_animation"};
    std::vector<BRITE::ModelHandle> m_models;
};

// The pose from code of several cases: root moved right by 1, to rest translation (1, 0.5, 0); tip turned a quarter
// turn counter-clockwise about +z at its own joint, its translation left at rest, (0, 0.5, 0).
//
//   root placed at (1, 0.5, 0), a move of (1, 0) from its rest placement (0, 0.5, 0): it takes a vertex v to
//   v + (1, 0).
//   tip placed by root: the quarter turn, at (0, 0.5, 0) + (1, 0.5, 0) = (1, 1, 0). It takes v to
//   R(v - (0, 1)) + (1, 1), where its rest placement was (0, 1) and R takes (x, y) to (-y, x).
//
//   v4 (0.5, 2):  tip:  (0.5, 1) -R-> (-1, 0.5)  + (1, 1) = (0, 1.5)
//   v5 (-0.5, 2): tip:  (-0.5, 1) -R-> (-1, -0.5) + (1, 1) = (0, 0.5)
//   v2 (0.5, 1):  root (1.5, 1); tip (0.5, 0) -R-> (0, 0.5) + (1, 1) = (1, 1.5); half each: (1.25, 1.25)
//   v3 (-0.5, 1): root (0.5, 1); tip (-0.5, 0) -R-> (0, -0.5) + (1, 1) = (1, 0.5); half each: (0.75, 0.75)
//   v0 (-0.5, 0) -> (0.5, 0); v1 (0.5, 0) -> (1.5, 0)
BRITE::ModelPose MovedAndTurned() {
    BRITE::BoneTransform root;
    root.Translation = {1.0f, 0.5f, 0.0f};
    BRITE::BoneTransform tip;
    tip.Translation = {0.0f, 0.5f, 0.0f};
    tip.Rotation = QuarterTurnAboutZ();
    return BRITE::ModelPose::FromBones({root, tip});
}

} // namespace

// The skeleton and clips as the file wrote them, names to indices.
//
// Each clip runs from 0 s to 1 s: 61 keyframes at 60 a second, (61 - 1) / 60 = 1 s. Tip's rest is its translation
// relative to root, (0, 0.5, 0), not where it is placed, (0, 1, 0).
//
// Mutations: the rest read as the placement raylib keeps (no RelativeTo) -> tip's rest reads (0, 1, 0); a clip's
// length counted as keyframes / 60 -> 61 / 60 = 1.016667 s.
TEST_F(SkeletalAnimationTest, ASkinnedModelKeepsItsBonesAndTheClipsOfItsFile) {
    const BRITE::ModelHandle model = Arm();
    BRITE::ModelSkeleton skeleton;
    ASSERT_TRUE(m_backend.ReadModelSkeleton(model, skeleton));
    ASSERT_EQ(skeleton.Bones.size(), 2u);
    EXPECT_EQ(skeleton.Bones[0].Name, "root");
    EXPECT_EQ(skeleton.Bones[0].Parent, -1);
    ExpectAt(skeleton.Bones[0].Rest.Translation, 0.0f, 0.5f, "root's rest");
    EXPECT_EQ(skeleton.Bones[1].Name, "tip");
    EXPECT_EQ(skeleton.Bones[1].Parent, 0);
    ExpectAt(skeleton.Bones[1].Rest.Translation, 0.0f, 0.5f, "tip's rest is relative to root");
    EXPECT_NEAR(skeleton.Bones[1].Rest.Rotation.w, 1.0f, EPSILON) << "tip's rest is unturned";
    EXPECT_NEAR(skeleton.Bones[1].Rest.Scale.y, 1.0f, EPSILON) << "tip's rest is unscaled";

    ASSERT_EQ(skeleton.Clips.size(), 2u);
    EXPECT_EQ(skeleton.Clips[SLIDE].Name, "slide");
    EXPECT_NEAR(skeleton.Clips[SLIDE].Duration, 1.0f, EPSILON);
    EXPECT_EQ(skeleton.Clips[LIFT].Name, "lift");
    EXPECT_NEAR(skeleton.Clips[LIFT].Duration, 1.0f, EPSILON);

    EXPECT_EQ(BRITE::FindBone(skeleton, "tip"), 1);
    EXPECT_EQ(BRITE::FindClip(skeleton, "lift"), LIFT);
    EXPECT_EQ(BRITE::FindBone(skeleton, "elbow"), -1);
    EXPECT_EQ(BRITE::FindClip(skeleton, "wave"), -1);

    // The rest as a pose from code draws the model at rest: tip's top corner where it is written.
    std::vector<BRITE::BoneTransform> rest;
    for (const BRITE::SkeletonBone& bone : skeleton.Bones)
        rest.push_back(bone.Rest);
    const std::vector<BRITE::Vector3> atRest = Posed(model, BRITE::ModelPose::FromBones(rest));
    ExpectAt(atRest[4], 0.5f, 2.0f, "v4 under the rest as a pose");
    ExpectAt(atRest[2], 0.5f, 1.0f, "v2 under the rest as a pose");
}

// One clip at a time, at times the caller names.
//
// "slide" at 0.5 s: tip at (0.5, 0.5, 0) relative to root, placed at (0.5, 1, 0): a move of (0.5, 0) from its rest
// placement (0, 1). Root does not move.
//   v4 (0.5, 2) -> (1, 2); v5 (-0.5, 2) -> (0, 2)
//   v2 (0.5, 1) -> half of (0, 0) and (0.5, 0) = a move of (0.25, 0): (0.75, 1); v3 -> (-0.25, 1)
//   v0, v1 stay.
// "lift" at 0.25 s: root at (0, 0.75, 0), a move of (0, 0.25), and tip, placed by root, moves with it: every vertex
// moves (0, 0.25). v0 (-0.5, 0) -> (-0.5, 0.25); v4 (0.5, 2) -> (0.5, 2.25).
//
// Mutations: the time read as a keyframe rather than seconds (0.5 is keyframe 0.5, not 30) -> v4 at (0.508333, 2);
// the clip time read off the wall clock instead of the command -> v4 wherever the clock is; the clip index ignored
// (always clip 0) -> "lift" draws as "slide".
TEST_F(SkeletalAnimationTest, OneClipPosesTheModelAtTheTimeTheDrawNames) {
    const BRITE::ModelHandle model = Arm();

    const std::vector<BRITE::Vector3> slid = Posed(model, BRITE::ModelPose::FromClip(SLIDE, 0.5f));
    ExpectAt(slid[0], -0.5f, 0.0f, "slide 0.5 s: v0");
    ExpectAt(slid[1], 0.5f, 0.0f, "slide 0.5 s: v1");
    ExpectAt(slid[2], 0.75f, 1.0f, "slide 0.5 s: v2");
    ExpectAt(slid[3], -0.25f, 1.0f, "slide 0.5 s: v3");
    ExpectAt(slid[4], 1.0f, 2.0f, "slide 0.5 s: v4");
    ExpectAt(slid[5], 0.0f, 2.0f, "slide 0.5 s: v5");

    const std::vector<BRITE::Vector3> lifted = Posed(model, BRITE::ModelPose::FromClip(LIFT, 0.25f));
    ExpectAt(lifted[0], -0.5f, 0.25f, "lift 0.25 s: v0");
    ExpectAt(lifted[4], 0.5f, 2.25f, "lift 0.25 s: v4");
}

// A time outside the clip is held to its ends: before the start, its first keyframe; past the end, its last. The
// caller loops a clip that loops.
//
// "slide" at -1 s: its first keyframe, tip at its rest (0, 0.5, 0): v4 stays at (0.5, 2).
// "slide" at 5 s: its last, tip at (1, 0.5, 0), a move of (1, 0): v4 at (1.5, 2); v2 moves half of it, (1, 1).
//
// Mutations: the time wrapped into the clip instead (5 s is 0 s of the fifth loop after the first) -> v4 at (0.5, 2)
// at 5 s; the end not held (keyframe 300 handed to raylib, which wraps it to 300 mod 61 = 56, tip at 56/60 =
// 0.933333) -> v4 at (1.433333, 2).
TEST_F(SkeletalAnimationTest, ATimeOutsideTheClipIsHeldToItsEnds) {
    const BRITE::ModelHandle model = Arm();

    const std::vector<BRITE::Vector3> before = Posed(model, BRITE::ModelPose::FromClip(SLIDE, -1.0f));
    ExpectAt(before[4], 0.5f, 2.0f, "slide at -1 s: v4");

    const std::vector<BRITE::Vector3> after = Posed(model, BRITE::ModelPose::FromClip(SLIDE, 5.0f));
    ExpectAt(after[4], 1.5f, 2.0f, "slide at 5 s: v4");
    ExpectAt(after[2], 1.0f, 1.0f, "slide at 5 s: v2");

    const std::vector<BRITE::Vector3> notANumber = Posed(model, BRITE::ModelPose::FromClip(SLIDE, std::nanf("")));
    ExpectAt(notANumber[4], 0.5f, 2.0f, "slide at not-a-number seconds: its first keyframe");
}

// Two clips blended, each at its own time: "slide" (A) at 0.5 s and "lift" (B) at 0.5 s.
//
// A alone places root at (0, 0.5) and tip at (0.5, 1). B alone places root at (0, 1) and tip, by root, at (0, 1.5).
// A weight w moves each bone's placement from A's toward B's by w:
//   root at (0, 0.5 + 0.5 w): a move of (0, 0.5 w) from its rest placement (0, 0.5)
//   tip at (0.5 - 0.5 w, 1 + 0.5 w): a move of (0.5 (1 - w), 0.5 w) from its rest placement (0, 1)
//
// w = 0.5: root moves (0, 0.25), tip (0.25, 0.25).
//   v4 (0.5, 2) -> (0.75, 2.25); v0 (-0.5, 0) -> (-0.5, 0.25); v2 (0.5, 1) moves half of each, (0.125, 0.25):
//   (0.625, 1.25).
// w = 0.25: root moves (0, 0.125), tip (0.375, 0.125).
//   v4 -> (0.875, 2.125); v2 moves (0.1875, 0.125): (0.6875, 1.125).
// w = 1.5 is held to 1, B alone: everything moves (0, 0.5): v4 (0.5, 2.5).
//
// A 50/50 blend reads the same whichever clip the weight favours, so it cannot tell the weight's direction; 0.25 can.
// Mutations: the weight's direction reversed (1 - w) -> at w = 0.25 v4 at (0.625, 2.375); the weight not held to 0..1
// (raylib then leaves the buffers as the last pose left them) -> at 1.5, v4 at the w = 0.25 pose's (0.875, 2.125); B
// sampled at A's time -> the last blend's lift at 0.5 s, v4 (0.5, 2.5).
TEST_F(SkeletalAnimationTest, TwoClipsBlendByWeightEachAtItsOwnTime) {
    const BRITE::ModelHandle model = Arm();

    const std::vector<BRITE::Vector3> even =
        Posed(model, BRITE::ModelPose::FromBlend({SLIDE, 0.5f}, {LIFT, 0.5f}, 0.5f));
    ExpectAt(even[4], 0.75f, 2.25f, "50/50: v4");
    ExpectAt(even[0], -0.5f, 0.25f, "50/50: v0");
    ExpectAt(even[2], 0.625f, 1.25f, "50/50: v2");

    const std::vector<BRITE::Vector3> quarter =
        Posed(model, BRITE::ModelPose::FromBlend({SLIDE, 0.5f}, {LIFT, 0.5f}, 0.25f));
    ExpectAt(quarter[4], 0.875f, 2.125f, "a quarter toward lift: v4");
    ExpectAt(quarter[2], 0.6875f, 1.125f, "a quarter toward lift: v2");

    const std::vector<BRITE::Vector3> beyond =
        Posed(model, BRITE::ModelPose::FromBlend({SLIDE, 0.5f}, {LIFT, 0.5f}, 1.5f));
    ExpectAt(beyond[4], 0.5f, 2.5f, "a weight of 1.5 is lift alone: v4");

    // B at its own time: lift at 0.25 s alone (w = 1) moves everything (0, 0.25).
    const std::vector<BRITE::Vector3> ownTime =
        Posed(model, BRITE::ModelPose::FromBlend({SLIDE, 0.5f}, {LIFT, 0.25f}, 1.0f));
    ExpectAt(ownTime[4], 0.5f, 2.25f, "B at its own time: v4");
}

// A pose from code: every bone relative to its parent, placed down the chain (MovedAndTurned, above).
//
// Mutations: each bone placed as if it had no parent (tip at (0, 0.5) with the quarter turn) -> v4 at
// R(0.5, 1) + (0, 0.5) = (-1, 0.5) + (0, 0.5) = (-1, 1); the rotation dropped -> v4 at (0.5, 1) + (1, 1) = (1.5, 2).
TEST_F(SkeletalAnimationTest, APoseFromCodePlacesEachBoneByItsParent) {
    const BRITE::ModelHandle model = Arm();
    const std::vector<BRITE::Vector3> posed = Posed(model, MovedAndTurned());
    ExpectAt(posed[0], 0.5f, 0.0f, "v0");
    ExpectAt(posed[1], 1.5f, 0.0f, "v1");
    ExpectAt(posed[2], 1.25f, 1.25f, "v2");
    ExpectAt(posed[3], 0.75f, 0.75f, "v3");
    ExpectAt(posed[4], 0.0f, 1.5f, "v4");
    ExpectAt(posed[5], 0.0f, 0.5f, "v5");

    // The normals turn with their bones: a quarter turn about +z leaves +z as it is, and they read back unit length.
    std::vector<BRITE::MeshData> meshes;
    ASSERT_TRUE(m_backend.ReadPosedModelMeshes(model, MovedAndTurned(), meshes));
    ASSERT_EQ(meshes[0].Normals.size(), 6u);
    EXPECT_NEAR(meshes[0].Normals[4].z, 1.0f, EPSILON);
}

// A pose the model cannot take draws it at rest: a clip it does not have, or a pose from code with a transform too
// many. v4 at rest is (0.5, 2), and a posed draw before each leaves the buffers holding another pose.
//
// Mutation: the count checked as "at least one per bone" -> the three-transform pose is taken, v4 at (0, 1.5).
TEST_F(SkeletalAnimationTest, APoseTheModelCannotTakeDrawsItAtRest) {
    const BRITE::ModelHandle model = Arm();
    BRITE::ModelPose tooMany = MovedAndTurned();
    tooMany.Bones.push_back(BRITE::BoneTransform{});

    Posed(model, BRITE::ModelPose::FromClip(SLIDE, 1.0f));
    ExpectAt(Posed(model, tooMany)[4], 0.5f, 2.0f, "a transform too many: v4 at rest");
    Posed(model, BRITE::ModelPose::FromClip(SLIDE, 1.0f));
    ExpectAt(Posed(model, BRITE::ModelPose::FromClip(7, 0.5f))[4], 0.5f, 2.0f, "a clip the model lacks: v4 at rest");
    ExpectAt(Posed(model, BRITE::ModelPose::FromBlend({SLIDE, 0.5f}, {-1, 0.5f}, 0.5f))[4], 0.5f, 2.0f,
             "a blend with a clip the model lacks: v4 at rest");
    ExpectAt(Posed(model, BRITE::ModelPose{})[4], 0.5f, 2.0f, "no pose: v4 at rest");

    std::vector<BRITE::MeshData> rest;
    ASSERT_TRUE(m_backend.ReadModelMeshes(model, rest));
    ExpectAt(rest[0].Positions[4], 0.5f, 2.0f, "ReadModelMeshes reads the rest geometry after a posed draw");
}

// Two draws of ONE model in ONE pass, each in its own pose, drawn side by side (the picture above).
//
//   draw 1 at x = -1.5, MovedAndTurned with root put back at rest: only the tip turned, at its rest placement (0, 1).
//     Its upper square becomes v3 (-0.25, 0.75), v2 (0.25, 1.25), v4 (-1, 1.5), v5 (-1, 0.5) -- v4 is
//     R(0.5, 1) + (0, 1) = (-1, 1.5) -- which covers (-0.75, 1): at x = -0.75 it runs from y 0.58 (the edge v5 v3)
//     to y 1.45 (the edge v2 v4). At rest nothing is left of x = -0.5. In the world: (-2.25, 1).
//   draw 2 at x = +1.5, "slide" at 1 s: tip moved (1, 0). Its upper square is v3 (0, 1), v2 (1, 1), v4 (1.5, 2),
//     v5 (0.5, 2): at y = 1.75 it spans x 0.375..1.375, so it covers (1, 1.75); at rest that row spans -0.5..0.5,
//     and the turned pose rises no higher than 1.5. In the world: (2.5, 1.75).
//
// Each must show its own pose and not the other's: draw 1's turned tip at (-2.25, 1), and nothing at
// (-1.5 + 1, 1.75) = (-0.5, 1.75), where it would show had it drawn the slide; draw 2's slid tip at (2.5, 1.75), and
// nothing at (1.5, 1.75), where it would show had it drawn the turn (which reaches no higher than 1.5) or the rest.
// Both lower squares are drawn: (-1.5, 0.25) and (1.5, 0.25).
//
// Mutations: the pose applied once per model per pass (the first draw's) -> draw 2 draws the turn: nothing at
// (2.5, 1.75); the last draw's pose applied to all (posing before the draw loop) -> draw 1 draws the slide: drawn at
// (-0.5, 1.75), nothing at (-2.25, 1).
TEST_F(SkeletalAnimationTest, TwoDrawsOfOneModelInOnePassEachDrawTheirOwnPose) {
    const BRITE::ModelHandle model = Arm();
    BRITE::ModelPose turned = MovedAndTurned();
    turned.Bones[0].Translation = {0.0f, 0.5f, 0.0f};

    const std::vector<BRITE::Color> picture =
        Picture({Draw(model, -1.5f, turned), Draw(model, 1.5f, BRITE::ModelPose::FromClip(SLIDE, 1.0f))});
    EXPECT_TRUE(Drawn(picture, -1.5f, 0.25f)) << "draw 1's lower square";
    EXPECT_TRUE(Drawn(picture, 1.5f, 0.25f)) << "draw 2's lower square";
    EXPECT_TRUE(Drawn(picture, -2.25f, 1.0f)) << "draw 1's turned tip";
    EXPECT_FALSE(Drawn(picture, -0.5f, 1.75f)) << "draw 1 did not draw draw 2's slide";
    EXPECT_TRUE(Drawn(picture, 2.5f, 1.75f)) << "draw 2's slid tip";
    EXPECT_FALSE(Drawn(picture, 1.5f, 1.75f)) << "draw 2 did not draw draw 1's turn, nor the rest";
}

// The same two draws see-through, at alpha 128: a translucent draw's meshes are drawn after every opaque one, sorted
// farthest first, one mesh at a time -- so a draw is posed where its mesh is drawn, not where the pass lists it. Each
// still shows its own pose. White at alpha 128 over the black clear is 255 x 128 / 255 = 128 a channel, so "drawn"
// here is above 100, and "not drawn" is the clear, below it.
//
// Mutations: the pose put in the buffers only by the opaque stage's call -> neither draw is posed where it is drawn,
// both show the last pose posed: draw 1 the slide, drawn at (-0.5, 1.75); the pose taken as in the buffers whenever
// the model was posed in this pass, whichever command posed it -> draw 2 draws draw 1's turn: nothing at (2.5, 1.75).
TEST_F(SkeletalAnimationTest, TwoSeeThroughDrawsOfOneModelEachDrawTheirOwnPose) {
    const BRITE::ModelHandle model = Arm();
    BRITE::ModelPose turned = MovedAndTurned();
    turned.Bones[0].Translation = {0.0f, 0.5f, 0.0f};

    const std::vector<BRITE::Color> picture =
        Picture({Draw(model, -1.5f, turned, 128), Draw(model, 1.5f, BRITE::ModelPose::FromClip(SLIDE, 1.0f), 128)});
    EXPECT_TRUE(Drawn(picture, -1.5f, 0.25f, 100)) << "draw 1's lower square";
    EXPECT_TRUE(Drawn(picture, -2.25f, 1.0f, 100)) << "draw 1's turned tip";
    EXPECT_FALSE(Drawn(picture, -0.5f, 1.75f, 100)) << "draw 1 did not draw draw 2's slide";
    EXPECT_TRUE(Drawn(picture, 2.5f, 1.75f, 100)) << "draw 2's slid tip";
    EXPECT_FALSE(Drawn(picture, 1.5f, 1.75f, 100)) << "draw 2 did not draw draw 1's turn, nor the rest";
}

// A draw with no pose after a posed one -- in the same pass, and in the next -- draws the model at rest, though the
// posed draw left its pose in the model's vertex buffers.
//
//   draw 1 at x = -1.5, "slide" at 1 s; draw 2 at x = +1.5, no pose: at rest its upper square spans x -0.5..0.5, so
//   it covers (1.5, 1.75) and not (2.5, 1.75), which the slide covers (the case above).
//
// Mutation: the rest geometry not put back -> draw 2 draws the slide: nothing at (1.5, 1.75), drawn at (2.5, 1.75).
TEST_F(SkeletalAnimationTest, ADrawWithNoPoseAfterAPosedOneDrawsTheModelAtRest) {
    const BRITE::ModelHandle model = Arm();
    const std::vector<BRITE::Color> samePass =
        Picture({Draw(model, -1.5f, BRITE::ModelPose::FromClip(SLIDE, 1.0f)), Draw(model, 1.5f)});
    EXPECT_TRUE(Drawn(samePass, -0.5f, 1.75f)) << "draw 1's slid tip";
    EXPECT_TRUE(Drawn(samePass, 1.5f, 1.75f)) << "draw 2 at rest";
    EXPECT_FALSE(Drawn(samePass, 2.5f, 1.75f)) << "draw 2 did not draw the slide";

    Picture({Draw(model, 1.5f, BRITE::ModelPose::FromClip(SLIDE, 1.0f))});
    const std::vector<BRITE::Color> nextPass = Picture({Draw(model, 1.5f)});
    EXPECT_TRUE(Drawn(nextPass, 1.5f, 1.75f)) << "the next pass's draw at rest";
    EXPECT_FALSE(Drawn(nextPass, 2.5f, 1.75f)) << "the next pass's draw did not keep the last pass's slide";
}

// A LIT posed draw is shaded with its posed normals. Tip turned 60 degrees about +y at its joint, (0, 1, 0) -- the
// quaternion (0, sin 30, 0, cos 30) = (0, 0.5, 0, 0.866025). The turn takes (x, y, z) to
// (x cos 60 + z sin 60, y, -x sin 60 + z cos 60) = (0.5 x + 0.866025 z, y, -0.866025 x + 0.5 z), so:
//
//   v4 (0.5, 2, 0):  (0.5, 1, 0) from the joint -> (0.25, 1, -0.433013) -> (0.25, 2, -0.433013)
//   v5 (-0.5, 2, 0): (-0.5, 1, 0) -> (-0.25, 1, 0.433013) -> (-0.25, 2, 0.433013)
//   v2 (0.5, 1, 0):  root (0.5, 1, 0); tip (0.5, 0, 0) -> (0.25, 0, -0.433013) + (0, 1, 0); half each:
//                    (0.375, 1, -0.216506)
//   v3 (-0.5, 1, 0): root (-0.5, 1, 0); tip (-0.25, 1, 0.433013); half each: (-0.375, 1, 0.216506)
//   v0, v1 stay.
//   Normals: +z turned is (sin 60, 0, cos 60) = (0.866025, 0, 0.5) for v4 and v5; v2 and v3 take half of +z and half
//   of that, (0.433013, 0, 0.75), of length sqrt(0.1875 + 0.5625) = 0.866025, so (0.5, 0, 0.866025); v0 and v1 +z.
//
// That geometry, built in code with those normals, is the reference: drawn lit at the same place under the same light
// -- one directional light travelling -x, from the side, and no ambient -- it must shade every pixel as the posed
// skinned draw does. Read at two points well inside the arm: (0, 1.75) on the upper square, (0, 0.75) on the lower.
// And the turn must show: the light comes from +x, so a +z normal at rest receives none (cos 90) and the arm at rest is
// black there, while the turned normal (0.866025, 0, 0.5) receives cos 30 = 0.866025 of it.
//
// Mutation: the posed normals left where raylib's skinner puts them (the colour buffer) -> the posed draw is shaded
// with its rest normals, as dark as the rest draw at (0, 1.75).
TEST_F(SkeletalAnimationTest, ALitPosedDrawIsShadedWithItsPosedNormals) {
    const BRITE::ModelHandle model = Arm();
    BRITE::ModelPose turned = MovedAndTurned();
    turned.Bones[0].Translation = {0.0f, 0.5f, 0.0f};
    turned.Bones[1].Rotation = {0.0f, 0.5f, 0.0f, 0.8660254f};

    BRITE::MeshData reference;
    reference.Positions = {{-0.5f, 0.0f, 0.0f},         {0.5f, 0.0f, 0.0f},         {0.375f, 1.0f, -0.2165064f},
                           {-0.375f, 1.0f, 0.2165064f}, {0.25f, 2.0f, -0.4330127f}, {-0.25f, 2.0f, 0.4330127f}};
    reference.Normals = {{0.0f, 0.0f, 1.0f},       {0.0f, 0.0f, 1.0f},       {0.5f, 0.0f, 0.8660254f},
                         {0.5f, 0.0f, 0.8660254f}, {0.8660254f, 0.0f, 0.5f}, {0.8660254f, 0.0f, 0.5f}};
    reference.Indices = {0, 1, 2, 0, 2, 3, 3, 2, 4, 3, 4, 5};
    const BRITE::ModelHandle baked = m_backend.LoadModelFromMesh(reference);
    ASSERT_NE(baked, BRITE::NullModelHandle);
    m_models.push_back(baked);

    // The posed geometry is the reference's: the read-back agrees with the hand-worked positions.
    const std::vector<BRITE::Vector3> posed = Posed(model, turned);
    for (std::size_t v = 0; v < 6; ++v) {
        EXPECT_NEAR(posed[v].x, reference.Positions[v].x, EPSILON) << "vertex " << v;
        EXPECT_NEAR(posed[v].y, reference.Positions[v].y, EPSILON) << "vertex " << v;
        EXPECT_NEAR(posed[v].z, reference.Positions[v].z, EPSILON) << "vertex " << v;
    }

    auto lit = [&](BRITE::ModelHandle drawn, BRITE::ModelPose pose) {
        BRITE::ModelDrawCommand draw = Draw(drawn, 0.0f, std::move(pose));
        draw.Material.Unlit = false;
        BRITE::Light light;
        light.Type = BRITE::LightType::Directional;
        light.Direction = {-1.0f, 0.0f, 0.0f};
        return Picture({draw}, {light});
    };
    const std::vector<BRITE::Color> skinned = lit(model, turned);
    const std::vector<BRITE::Color> expected = lit(baked, {});
    const std::vector<BRITE::Color> rest = lit(model, {});

    auto red = [](const std::vector<BRITE::Color>& pixels, float x, float y) {
        const int column = static_cast<int>(std::floor((x + 3.75f) * 8.0f));
        const int row = static_cast<int>(std::floor((5.0f - y) * 8.0f));
        return static_cast<int>(pixels.at(static_cast<std::size_t>(row * SIZE + column)).r);
    };
    EXPECT_GT(red(expected, 0.0f, 1.75f), 0) << "the reference is drawn and lit";
    EXPECT_GT(red(expected, 0.0f, 1.75f), red(rest, 0.0f, 1.75f) + 60)
        << "the turn faces the upper square to the light";
    EXPECT_NEAR(red(skinned, 0.0f, 1.75f), red(expected, 0.0f, 1.75f), 2) << "upper square: the posed normals";
    EXPECT_NEAR(red(skinned, 0.0f, 0.75f), red(expected, 0.0f, 0.75f), 2) << "lower square: the posed normals";
}

// A model with no skin has no bones and no clips, ignores any pose, and draws exactly as it did before poses
// existed: the same pixels with a pose set as without one, and the same geometry read back posed or not.
//
// Mutation: a pose applied to a model with no skin (raylib's update on a model without bones does nothing, so the
// only way to break this is to touch its buffers) -> the pictures differ.
TEST_F(SkeletalAnimationTest, AModelWithNoSkinIgnoresAnyPose) {
    BRITE::MeshData square;
    square.Positions = {{-0.5f, 0.0f, 0.0f}, {0.5f, 0.0f, 0.0f}, {0.5f, 1.0f, 0.0f}, {-0.5f, 1.0f, 0.0f}};
    square.Normals.assign(4, {0.0f, 0.0f, 1.0f});
    square.Indices = {0, 1, 2, 0, 2, 3};
    const BRITE::ModelHandle model = m_backend.LoadModelFromMesh(square);
    ASSERT_NE(model, BRITE::NullModelHandle);
    m_models.push_back(model);

    BRITE::ModelSkeleton skeleton;
    ASSERT_TRUE(m_backend.ReadModelSkeleton(model, skeleton));
    EXPECT_TRUE(skeleton.Bones.empty());
    EXPECT_TRUE(skeleton.Clips.empty());
    EXPECT_EQ(m_backend.AddModelClips(model, WriteSkinnedGltf(m_folder, "clips", ArmJoints(), ArmClips()).c_str()), -1)
        << "a model with no skin takes no clips";

    const std::vector<BRITE::Color> plain = Picture({Draw(model, 0.0f)});
    const std::vector<BRITE::Color> posed = Picture({Draw(model, 0.0f, MovedAndTurned())});
    EXPECT_TRUE(Drawn(plain, 0.0f, 0.5f)) << "the square is drawn";
    EXPECT_EQ(plain.size(), posed.size());
    int differing = 0;
    for (std::size_t i = 0; i < plain.size() && i < posed.size(); ++i)
        differing += plain[i].r != posed[i].r || plain[i].g != posed[i].g || plain[i].b != posed[i].b;
    EXPECT_EQ(differing, 0) << "pixels a pose changed on a model with no skin";

    std::vector<BRITE::MeshData> rest, posedMeshes;
    ASSERT_TRUE(m_backend.ReadModelMeshes(model, rest));
    ASSERT_TRUE(m_backend.ReadPosedModelMeshes(model, MovedAndTurned(), posedMeshes));
    ASSERT_EQ(posedMeshes.size(), 1u);
    for (std::size_t v = 0; v < 4; ++v)
        ExpectAt(posedMeshes[0].Positions[v], rest[0].Positions[v].x, rest[0].Positions[v].y, "a vertex read posed");

    BRITE::ModelSkeleton none;
    EXPECT_FALSE(m_backend.ReadModelSkeleton(BRITE::NullModelHandle, none)) << "a handle that names no model";
    std::vector<BRITE::MeshData> nothing;
    EXPECT_FALSE(m_backend.ReadPosedModelMeshes(BRITE::NullModelHandle, MovedAndTurned(), nothing));
}

// The clips of another file made for the same skeleton join the model's, after its own; a file for another skeleton
// is refused whole.
//
//   "reach", in a file of its own on the same two joints: tip's translation (0, 0.5, 0) -> (0, 1.5, 0) over 1 s. At
//   1 s tip is placed at (0, 0.5) + (0, 1.5) = (0, 2), a move of (0, 1): v4 (0.5, 2) -> (0.5, 3).
//   A file whose skeleton has three joints (a "hand" below tip) moves three bones, not two: refused, and the model
//   keeps its three clips.
//
// Mutation: the bone count not checked -> the three-joint file's clip is added: 1 for -1, and four clips.
TEST_F(SkeletalAnimationTest, ClipsFromAnotherFileJoinTheModelsWhenTheyFitItsSkeleton) {
    const BRITE::ModelHandle model = Arm();
    const std::string reach =
        WriteSkinnedGltf(m_folder, "reach", ArmJoints(), {{"reach", {{1, {0.0f, 0.5f, 0.0f}, {0.0f, 1.5f, 0.0f}}}}});
    EXPECT_EQ(m_backend.AddModelClips(model, reach.c_str()), 1);

    std::vector<Joint> withHand = ArmJoints();
    withHand.push_back({"hand", 1, {0.0f, 0.5f, 0.0f}});
    const std::string threeBones =
        WriteSkinnedGltf(m_folder, "hand", withHand, {{"grip", {{2, {0.0f, 0.5f, 0.0f}, {0.0f, 1.0f, 0.0f}}}}});
    EXPECT_EQ(m_backend.AddModelClips(model, threeBones.c_str()), -1);

    BRITE::ModelSkeleton skeleton;
    ASSERT_TRUE(m_backend.ReadModelSkeleton(model, skeleton));
    ASSERT_EQ(skeleton.Clips.size(), 3u);
    EXPECT_EQ(skeleton.Clips[2].Name, "reach");
    ExpectAt(Posed(model, BRITE::ModelPose::FromClip(2, 1.0f))[4], 0.5f, 3.0f, "reach at 1 s: v4");
}

#ifdef BRITE_TEST_HAS_CONTENT
// A skinned model named by its content name is read through the content root in force, and so are its clips, which
// raylib reads from the file a second time: by name, outside the working directory, they could come from nowhere else.
TEST_F(SkeletalAnimationTest, AModelsClipsAreReadThroughTheContentRootAsTheModelIs) {
    WriteSkinnedGltf(m_folder, "arm", ArmJoints(), ArmClips());
    const BRITE::Content::ContentRoot root(std::make_shared<BRITE::Content::FolderSource>(m_folder.path));
    std::vector<std::string> outside;
    BRITE::Raylib::FileLoadRouting routing;
    routing.root = &root;
    routing.outside = [&](std::string_view path) { outside.emplace_back(path); };
    BRITE::ModelHandle model = BRITE::NullModelHandle;
    {
        const BRITE::Raylib::ScopedFileLoadRouting routed(routing);
        model = m_backend.LoadModel("arm.gltf");
    }
    ASSERT_NE(model, BRITE::NullModelHandle);
    m_models.push_back(model);
    BRITE::ModelSkeleton skeleton;
    ASSERT_TRUE(m_backend.ReadModelSkeleton(model, skeleton));
    EXPECT_EQ(skeleton.Bones.size(), 2u);
    EXPECT_EQ(skeleton.Clips.size(), 2u) << "the clips were read through the root";
    EXPECT_TRUE(outside.empty()) << (outside.empty() ? "" : outside.front());
}
#endif

// The two helpers that turn a command's numbers into raylib's, which need no window.
//
// ClipFrame: 0.5 s at 60 keyframes a second is keyframe 30; a 61-keyframe clip's last is 60; before 0 is 0.
// HeldBlendWeight: 0.25 stays; -1 is 0; 2 is 1; not a number is 0.
TEST(SkeletalAnimationNumbers, ATimeIsAKeyframeHeldToTheClipAndAWeightIsHeldToZeroToOne) {
    EXPECT_FLOAT_EQ(RaylibRenderBackend::ClipFrame(0.5f, 61), 30.0f);
    EXPECT_FLOAT_EQ(RaylibRenderBackend::ClipFrame(2.0f, 61), 60.0f);
    EXPECT_FLOAT_EQ(RaylibRenderBackend::ClipFrame(-0.25f, 61), 0.0f);
    EXPECT_FLOAT_EQ(RaylibRenderBackend::ClipFrame(std::nanf(""), 61), 0.0f);
    EXPECT_FLOAT_EQ(RaylibRenderBackend::HeldBlendWeight(0.25f), 0.25f);
    EXPECT_FLOAT_EQ(RaylibRenderBackend::HeldBlendWeight(-1.0f), 0.0f);
    EXPECT_FLOAT_EQ(RaylibRenderBackend::HeldBlendWeight(2.0f), 1.0f);
    EXPECT_FLOAT_EQ(RaylibRenderBackend::HeldBlendWeight(std::nanf("")), 0.0f);
}

// A backend written before skeletal animation existed still builds, and says it cannot.
TEST(SkeletalAnimationDefault, ABackendThatCannotAnimateSaysSo) {
    struct Minimal : BRITE::Backends::IRenderBackend {
        void SubmitRenderPass(const BRITE::RenderPass&) override {}
        BRITE::TextureHandle LoadRenderTexture(int, int) override {
            return BRITE::NullTextureHandle;
        }
        void UnloadRenderTexture(BRITE::TextureHandle) override {}
        bool ReadRenderTexture(BRITE::TextureHandle, int&, int&, std::vector<BRITE::Color>&) override {
            return false;
        }
        BRITE::TextureHandle LoadTexture(const char*) override {
            return BRITE::NullTextureHandle;
        }
        void UnloadTexture(BRITE::TextureHandle) override {}
        BRITE::ModelHandle LoadModel(const char*) override {
            return BRITE::NullModelHandle;
        }
        BRITE::ModelHandle LoadModelFromMesh(const BRITE::MeshData&) override {
            return BRITE::NullModelHandle;
        }
        void UnloadModel(BRITE::ModelHandle) override {}
        BRITE::ShaderHandle LoadShader(const char*, const char*) override {
            return BRITE::NullShaderHandle;
        }
        BRITE::ShaderHandle LoadShaderFromMemory(const char*, const char*) override {
            return BRITE::NullShaderHandle;
        }
        void UnloadShader(BRITE::ShaderHandle) override {}
        BRITE::EnvironmentMap LoadEnvironmentMap(const char*) override {
            return {};
        }
        void UnloadEnvironmentMap(BRITE::EnvironmentMap) override {}
        int GetShaderLocation(BRITE::ShaderHandle, const char*) override {
            return -1;
        }
        void SetShaderValue(BRITE::ShaderHandle, int, const void*, BRITE::Backends::ShaderUniformDataType) override {}
    } backend;
    BRITE::ModelSkeleton skeleton;
    skeleton.Bones.resize(1);
    EXPECT_FALSE(backend.ReadModelSkeleton(1, skeleton));
    EXPECT_TRUE(skeleton.Bones.empty());
    EXPECT_EQ(backend.AddModelClips(1, "clips.gltf"), -1);
    std::vector<BRITE::MeshData> meshes(1);
    EXPECT_FALSE(backend.ReadPosedModelMeshes(1, BRITE::ModelPose{}, meshes));
    EXPECT_TRUE(meshes.empty());
}

// A POSED SKINNED CASTER casts the shadow of its pose (RenderPass.hpp, ShadowSettings): the depth pass skins it as its
// draw does. The arm, posed MovedAndTurned, in front of a lit wall at z = -1, under a sun travelling (0.5, 0, -1) -- so
// its shadow falls on the wall half a unit to the right of the arm -- draws the same picture, shadow and all, as a
// plain model of exactly the posed geometry (ReadPosedModelMeshes) drawn the same way; at rest it draws another.
// Mutation: the depth pass does not pose its casters -> the skinned arm casts its rest shadow, red.
TEST_F(SkeletalAnimationTest, APosedSkinnedModelCastsTheShadowOfItsPose) {
    const BRITE::ModelHandle arm = Arm();
    std::vector<BRITE::MeshData> posed;
    ASSERT_TRUE(m_backend.ReadPosedModelMeshes(arm, MovedAndTurned(), posed));
    ASSERT_EQ(posed.size(), 1u);
    const BRITE::ModelHandle still = m_backend.LoadModelFromMesh(posed[0]);
    ASSERT_NE(still, BRITE::NullModelHandle);
    m_models.push_back(still);
    BRITE::MeshData wallMesh;
    wallMesh.Positions = {{-6, -4, -1}, {6, -4, -1}, {6, 6, -1}, {-6, 6, -1}};
    wallMesh.Normals.assign(4, {0, 0, 1});
    wallMesh.Indices = {0, 1, 2, 0, 2, 3};
    const BRITE::ModelHandle wall = m_backend.LoadModelFromMesh(wallMesh);
    m_models.push_back(wall);

    auto shadowed = [&](BRITE::ModelHandle model, const BRITE::ModelPose& pose) {
        BRITE::Camera3D camera{
            {0.25f, 1.0f, 5.0f}, {0.25f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 8.0f, BRITE::CameraProjection::Orthographic};
        const BRITE::TextureHandle target = m_backend.LoadRenderTexture(SIZE, SIZE);
        BRITE::RenderPass pass;
        pass.TargetFramebuffer = target;
        pass.Camera3DPtr = &camera;
        BRITE::Light sun;
        sun.Direction = {0.5f, 0.0f, -1.0f};
        pass.Lights = {sun};
        pass.AmbientIntensity = 0.3f;
        pass.Shadows.Enabled = true;
        pass.Shadows.MapSize = 1024;
        pass.Shadows.Distance = 20.0f;
        BRITE::ModelDrawCommand body{};
        body.Model = model;
        body.Material.DoubleSided = true;
        body.Rotation = {0, 0, 0, 1};
        body.Scale = {1, 1, 1};
        body.Pose = pose;
        BRITE::ModelDrawCommand back = body;
        back.Model = wall;
        back.Pose = {};
        pass.ModelCommands = {back, body};
        m_backend.SubmitRenderPass(pass);
        int width = 0, height = 0;
        std::vector<BRITE::Color> pixels;
        EXPECT_TRUE(m_backend.ReadRenderTexture(target, width, height, pixels));
        m_backend.UnloadRenderTexture(target);
        return pixels;
    };
    // At rest first: reading the posed meshes above left the pose in the arm's buffers, and the posed draw must find
    // them at rest, so only the depth pass's own posing can put the pose there in time for its shadow.
    const std::vector<BRITE::Color> rest = shadowed(arm, {});
    const std::vector<BRITE::Color> skinned = shadowed(arm, MovedAndTurned());
    const std::vector<BRITE::Color> plain = shadowed(still, {});
    int differing = 0, fromRest = 0;
    for (std::size_t i = 0; i < skinned.size(); ++i) {
        differing += std::abs(skinned[i].r - plain[i].r) > 2 ? 1 : 0;
        fromRest += std::abs(skinned[i].r - rest[i].r) > 2 ? 1 : 0;
    }
    EXPECT_EQ(differing, 0);
    EXPECT_GT(fromRest, 20);
}

// ---------------------------------------------------------------------------
// GPU SKINNING (RaylibRenderBackend.hpp): a posed draw skinned in the lit shader rather than on the CPU.
// ---------------------------------------------------------------------------

namespace {

// The largest difference in any channel of any pixel between two pictures, and how many pixels are not the black clear.
int LargestDifference(const std::vector<BRITE::Color>& a, const std::vector<BRITE::Color>& b) {
    if (a.size() != b.size())
        return 256;
    int largest = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        largest = std::max(largest, std::abs(a[i].r - b[i].r));
        largest = std::max(largest, std::abs(a[i].g - b[i].g));
        largest = std::max(largest, std::abs(a[i].b - b[i].b));
    }
    return largest;
}
int Covered(const std::vector<BRITE::Color>& pixels) {
    return static_cast<int>(std::count_if(pixels.begin(), pixels.end(),
                                          [](const BRITE::Color& c) { return c.r > 0 || c.g > 0 || c.b > 0; }));
}

// A light from the side and the front, travelling (-1, 0, -1): a +z normal receives cos 45 of it, and a normal turned
// toward +x more, so a pose's normals show in the shading.
BRITE::Light SideLight() {
    BRITE::Light light;
    light.Type = BRITE::LightType::Directional;
    light.Direction = {-1.0f, 0.0f, -1.0f};
    return light;
}

// The arm with `fillers` bones above it: a chain of bones at the model's origin, none moved by any clip, then the arm's
// root and tip, which the mesh is bound to. The arm draws exactly as the two-bone arm does -- every filler is placed at
// the origin, unturned, so root is placed at (0, 0.5, 0) and tip at (0, 1, 0) as before -- and "slide" moves tip.
std::vector<Joint> ArmBelow(int fillers) {
    std::vector<Joint> joints;
    for (int f = 0; f < fillers; ++f)
        joints.push_back({"filler" + std::to_string(f), f - 1, {0.0f, 0.0f, 0.0f}});
    joints.push_back({"root", fillers - 1, {0.0f, 0.5f, 0.0f}});
    joints.push_back({"tip", fillers, {0.0f, 0.5f, 0.0f}});
    return joints;
}
std::vector<Clip> SlideOfTip(int tip) {
    return {{"slide", {{tip, {0.0f, 0.5f, 0.0f}, {1.0f, 0.5f, 0.0f}}}}};
}

} // namespace

// A posed draw is skinned on the GPU and shades exactly as the CPU skinner's does. The same arm is drawn lit, under a
// light from the side, by this backend and by one whose device refuses the skinned shader -- which skins on the CPU, as
// every posed draw was before -- in four poses: moved and turned about z (MovedAndTurned); tip turned 60 degrees about
// y and stretched to 1.5 along its own x, so its normals turn by the inverse-transpose and not by the turn alone; a
// blend of two clips at their own times; one clip. The arm's normals here lean toward +x, (0.6, 0, 0.8), so an uneven
// stretch bends them: tip's stretch S = (1.5, 1, 1) takes the surface's direction (0.6, 0, 0.8) to (0.9, 0, 0.8), and
// its normal by the inverse-transpose to S^-1 (0.6, 0, 0.8) = (0.4, 0, 0.8) -- 48 degrees from z against 27, which the
// side light shades apart. (With the +z normals of the other cases a stretch along x or y leaves them where they are,
// and a skinner that turned normals by the bone's own matrix could not be told from one that does it right.)
//
// TOLERANCE: 2 levels in any channel of any pixel. Both draws run one fragment shader over the same triangles; only
// the vertices differ, by the rounding of two float evaluations of the same sums (the shader's dot products against the
// CPU skinner's Vector3Transform, an inverse-transpose by cofactors against MatrixInvert), a few parts in a million of
// a unit at most -- far below a pixel (an eighth of a unit) -- which can move a shaded value by a level, not more.
//
// Mutations: the bone matrices not sent to the shader -> every bone matrix is zero, the arm drawn as a point: nothing
// covered, the pictures differ by 255; the normals turned by the bone's matrix rather than its inverse-transpose ->
// the turned-and-stretched tip shades differently from the CPU skinner's.
TEST_F(SkeletalAnimationTest, APosedDrawIsSkinnedOnTheGpuAsTheCpuSkinsIt) {
    const BRITE::Vector3 leaning = {0.6f, 0.0f, 0.8f};
    const BRITE::ModelHandle model =
        m_backend.LoadModel(WriteSkinnedGltf(m_folder, "arm_gpu", ArmJoints(), ArmClips(), 0, leaning).c_str());
    ASSERT_NE(model, BRITE::NullModelHandle);
    m_models.push_back(model);
    EXPECT_TRUE(m_backend.ModelSkinsOnGpu(model));
    RaylibRenderBackend cpu;
    cpu.RefuseGpuSkinningForTest();
    const BRITE::ModelHandle onCpu =
        cpu.LoadModel(WriteSkinnedGltf(m_folder, "arm_cpu", ArmJoints(), ArmClips(), 0, leaning).c_str());
    ASSERT_NE(onCpu, BRITE::NullModelHandle);

    BRITE::ModelPose bent = MovedAndTurned();
    bent.Bones[0].Translation = {0.0f, 0.5f, 0.0f};
    bent.Bones[1].Rotation = {0.0f, 0.5f, 0.0f, 0.8660254f}; // 60 degrees about +y: (0, sin 30, 0, cos 30)
    bent.Bones[1].Scale = {1.5f, 1.0f, 1.0f};
    const std::vector<std::pair<const char*, BRITE::ModelPose>> poses = {
        {"moved and turned", MovedAndTurned()},
        {"turned and stretched", bent},
        {"a blend", BRITE::ModelPose::FromBlend({SLIDE, 0.5f}, {LIFT, 0.25f}, 0.25f)},
        {"one clip", BRITE::ModelPose::FromClip(LIFT, 0.75f)},
    };
    for (const auto& [name, pose] : poses) {
        BRITE::ModelDrawCommand gpuDraw = Draw(model, 0.0f, pose);
        gpuDraw.Material.Unlit = false;
        BRITE::ModelDrawCommand cpuDraw = gpuDraw;
        cpuDraw.Model = onCpu;
        const std::vector<BRITE::Color> gpuPicture = Picture({gpuDraw}, {SideLight()});
        EXPECT_EQ(m_backend.LastPassGpuSkinnedDraws(), 1) << name << ": skinned on the GPU";
        EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 0) << name << ": not on the CPU";
        const std::vector<BRITE::Color> cpuPicture = Picture({cpuDraw}, {SideLight()}, &cpu);
        EXPECT_EQ(cpu.LastPassGpuSkinnedDraws(), 0) << name << ": the refusing device skins on the CPU";
        EXPECT_EQ(cpu.LastPassCpuSkinnings(), 1) << name;
        // The arm's two unit squares cover 2 x 64 = 128 pixels at 8 a unit, less what a pose turns edge-on.
        EXPECT_GT(Covered(cpuPicture), 60) << name << ": the CPU skinner's arm is drawn";
        EXPECT_LE(LargestDifference(gpuPicture, cpuPicture), 2) << name;
    }
    EXPECT_FALSE(cpu.ModelSkinsOnGpu(onCpu)) << "a refused skinned shader skins every model on the CPU from then on";
    cpu.UnloadModel(onCpu);
}

// A draw at rest -- no pose, or a pose the model cannot take -- is not skinned at all: it is drawn by the shader every
// unskinned model is drawn with, from the bound geometry, as before GPU skinning existed. And the rest AS a pose (each
// bone's rest transform from code) is skinned by the identity: each bone's matrix takes its rest placement to itself,
// so every vertex stays where it is written, and the draw matches the unskinned one within the tolerance above.
//
// Mutation: a draw at rest skinned with the last pose's bones (the rest taken as posed) -> the rest draw after the
// slide shows the slide.
TEST_F(SkeletalAnimationTest, ARestDrawOfASkinnedModelIsTheUnskinnedDraw) {
    const BRITE::ModelHandle model = Arm();
    BRITE::ModelSkeleton skeleton;
    ASSERT_TRUE(m_backend.ReadModelSkeleton(model, skeleton));
    std::vector<BRITE::BoneTransform> rest;
    for (const BRITE::SkeletonBone& bone : skeleton.Bones)
        rest.push_back(bone.Rest);
    // The bound geometry, as a model with no skin.
    std::vector<BRITE::MeshData> bound;
    ASSERT_TRUE(m_backend.ReadModelMeshes(model, bound));
    ASSERT_EQ(bound.size(), 1u);
    const BRITE::ModelHandle plain = m_backend.LoadModelFromMesh(bound[0]);
    ASSERT_NE(plain, BRITE::NullModelHandle);
    m_models.push_back(plain);

    auto lit = [&](BRITE::ModelHandle drawn, BRITE::ModelPose pose) {
        BRITE::ModelDrawCommand draw = Draw(drawn, 0.0f, std::move(pose));
        draw.Material.Unlit = false;
        return Picture({draw}, {SideLight()});
    };
    const std::vector<BRITE::Color> unskinned = lit(plain, {});
    EXPECT_GT(Covered(unskinned), 100) << "two unit squares at 8 pixels a unit: 128 pixels";

    Picture({Draw(model, 0.0f, BRITE::ModelPose::FromClip(SLIDE, 1.0f))}); // a pose left behind
    const std::vector<BRITE::Color> atRest = lit(model, {});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedDraws(), 0) << "no pose: not skinned";
    EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 0);
    EXPECT_LE(LargestDifference(atRest, unskinned), 2) << "no pose";

    const std::vector<BRITE::Color> cannot = lit(model, BRITE::ModelPose::FromClip(7, 0.5f));
    EXPECT_EQ(m_backend.LastPassGpuSkinnedDraws(), 0) << "a clip the model lacks: not skinned";
    EXPECT_EQ(LargestDifference(cannot, atRest), 0) << "a pose it cannot take is the rest draw, bit for bit";

    const std::vector<BRITE::Color> restAsAPose = lit(model, BRITE::ModelPose::FromBones(rest));
    EXPECT_EQ(m_backend.LastPassGpuSkinnedDraws(), 1) << "the rest as a pose is skinned";
    EXPECT_LE(LargestDifference(restAsAPose, unskinned), 2) << "the rest as a pose";
}

// A draw's pose stays with it: the next draw of the same model, in the same pass or the next, is skinned by its own
// pose alone. (The pictures are the ones worked by hand above, TwoDrawsOfOneModelInOnePassEachDrawTheirOwnPose.)
//
//   Same pass: "slide" at 1 s at x = -1.5 -- its slid tip covers (-0.5, 1.75) -- then the turned tip at x = +1.5 --
//   which covers (1.5 - 0.75, 1) = (0.75, 1), and does not reach (2.5, 1.75), where the slide drawn at +1.5 would.
//   Next pass: the turned tip at +1.5 alone, after a pass that drew the slide there: (0.75, 1) and not (2.5, 1.75).
//
// Mutation: a draw's bones kept for whichever draw of the model comes next (worked out once per model, not per draw)
// -> the turned draw shows the slide: drawn at (2.5, 1.75), not at (0.75, 1).
TEST_F(SkeletalAnimationTest, APoseOnTheGpuDoesNotLeakIntoTheNextDraw) {
    const BRITE::ModelHandle model = Arm();
    BRITE::ModelPose turned = MovedAndTurned();
    turned.Bones[0].Translation = {0.0f, 0.5f, 0.0f};

    const std::vector<BRITE::Color> samePass =
        Picture({Draw(model, -1.5f, BRITE::ModelPose::FromClip(SLIDE, 1.0f)), Draw(model, 1.5f, turned)});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedDraws(), 2);
    EXPECT_TRUE(Drawn(samePass, -0.5f, 1.75f)) << "the slide's tip";
    EXPECT_TRUE(Drawn(samePass, 0.75f, 1.0f)) << "the turned tip, in the same pass";
    EXPECT_FALSE(Drawn(samePass, 2.5f, 1.75f)) << "the turned draw did not take the slide";

    Picture({Draw(model, 1.5f, BRITE::ModelPose::FromClip(SLIDE, 1.0f))});
    const std::vector<BRITE::Color> nextPass = Picture({Draw(model, 1.5f, turned)});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedDraws(), 1);
    EXPECT_TRUE(Drawn(nextPass, 0.75f, 1.0f)) << "the turned tip, in the next pass";
    EXPECT_FALSE(Drawn(nextPass, 2.5f, 1.75f)) << "the next pass did not keep the last pass's slide";
}

// A model with no skin is drawn exactly as before: by the same unskinned program, whatever skinned draws come before
// it in the pass. A square at x = 2.5, lit, alone and then after a posed arm at x = -2 in the same pass: the square's
// side of the picture (x from 0.75, columns 36 to 63 -- (0.75 + 3.75) x 8 = 36) is the same, bit for bit. And only
// the skinned variant has the bone array at all.
//
// Mutation: the unskinned program not put back after a skinned draw -> the square is drawn by the skinned shader, its
// vertices sent to bone 1 by the attribute default (0, 0, 0, 1) -- weight 1 on the fourth, whose index reads 1 --
// moved or gone.
TEST_F(SkeletalAnimationTest, AModelWithNoSkinIsDrawnByTheSameProgramAfterASkinnedOne) {
    const BRITE::ModelHandle arm = Arm();
    BRITE::MeshData square;
    square.Positions = {{-0.5f, 0.0f, 0.0f}, {0.5f, 0.0f, 0.0f}, {0.5f, 1.0f, 0.0f}, {-0.5f, 1.0f, 0.0f}};
    square.Normals.assign(4, {0.0f, 0.0f, 1.0f});
    square.Indices = {0, 1, 2, 0, 2, 3};
    const BRITE::ModelHandle plain = m_backend.LoadModelFromMesh(square);
    ASSERT_NE(plain, BRITE::NullModelHandle);
    m_models.push_back(plain);

    BRITE::ModelDrawCommand squareDraw = Draw(plain, 2.5f);
    squareDraw.Material.Unlit = false;
    BRITE::ModelDrawCommand armDraw = Draw(arm, -2.0f, BRITE::ModelPose::FromClip(LIFT, 0.5f));
    armDraw.Material.Unlit = false;
    const std::vector<BRITE::Color> alone = Picture({squareDraw}, {SideLight()});
    const std::vector<BRITE::Color> after = Picture({armDraw, squareDraw}, {SideLight()});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedDraws(), 1);
    EXPECT_TRUE(Drawn(alone, 2.5f, 0.5f, 100)) << "the square is drawn, lit";
    int differing = 0;
    for (int row = 0; row < SIZE; ++row)
        for (int column = 36; column < SIZE; ++column) {
            const BRITE::Color a = alone[static_cast<std::size_t>(row * SIZE + column)];
            const BRITE::Color b = after[static_cast<std::size_t>(row * SIZE + column)];
            differing += a.r != b.r || a.g != b.g || a.b != b.b || a.a != b.a;
        }
    EXPECT_EQ(differing, 0) << "pixels of the square a skinned draw before it changed";

    EXPECT_FALSE(m_backend.PbrVariantHasUniform(false, 0, "boneRows")) << "the unskinned program has no bones";
    EXPECT_TRUE(m_backend.SkinnedVariantHasUniform("boneRows"));
}

// THE BONE CAP. The skinned shader holds MostGpuSkinBones = 64 bones, three vectors each: boneRows[0] to
// boneRows[3 x 64 - 1] = boneRows[191], and no boneRows[192]. A model of 64 bones is skinned on the GPU; one of 65 on
// the CPU, as every posed draw was before, and draws the same.
//
//   Each is the arm below a chain of fillers (ArmBelow): 62 fillers + root + tip = 64 bones, the mesh bound to bones 62
//   and 63; 63 fillers + root + tip = 65, bound to bones 63 and 64 -- the last bone past the shader's array. "slide" at
//   1 s moves tip (1, 0), so the slid tip covers (1, 1.75) at x = 0, where nothing is at rest (the cases above).
//
// Mutation: the cap not checked (every skin on the GPU) -> the 65-bone model is skinned in the shader, whose array has
// no bone 64: tip's vertices are taken by the last bone it has, root, which the slide does not move -- the slid tip is
// not drawn, and the model reads as skinned on the GPU.
TEST_F(SkeletalAnimationTest, AModelOverTheBoneCapIsSkinnedOnTheCpu) {
    ASSERT_EQ(RaylibRenderBackend::MostGpuSkinBones, 64);
    EXPECT_TRUE(m_backend.SkinnedVariantHasUniform("boneRows[191]")) << "the last row of bone 63";
    EXPECT_FALSE(m_backend.SkinnedVariantHasUniform("boneRows[192]")) << "there is no bone 64";

    auto load = [&](const char* name, int fillers) {
        const BRITE::ModelHandle model =
            m_backend.LoadModel(WriteSkinnedGltf(m_folder, name, ArmBelow(fillers), SlideOfTip(fillers + 1),
                                                 static_cast<unsigned char>(fillers))
                                    .c_str());
        EXPECT_NE(model, BRITE::NullModelHandle);
        m_models.push_back(model);
        BRITE::ModelSkeleton skeleton;
        EXPECT_TRUE(m_backend.ReadModelSkeleton(model, skeleton));
        EXPECT_EQ(skeleton.Bones.size(), static_cast<std::size_t>(fillers + 2)) << name;
        return model;
    };
    const BRITE::ModelHandle atCap = load("cap64", 62);
    const BRITE::ModelHandle overCap = load("cap65", 63);
    EXPECT_TRUE(m_backend.ModelSkinsOnGpu(atCap));
    EXPECT_FALSE(m_backend.ModelSkinsOnGpu(overCap));

    const std::vector<BRITE::Color> gpu = Picture({Draw(atCap, 0.0f, BRITE::ModelPose::FromClip(0, 1.0f))});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedDraws(), 1) << "64 bones: on the GPU";
    EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 0);
    EXPECT_TRUE(Drawn(gpu, 1.0f, 1.75f)) << "64 bones: the slid tip";

    const std::vector<BRITE::Color> cpu = Picture({Draw(overCap, 0.0f, BRITE::ModelPose::FromClip(0, 1.0f))});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedDraws(), 0) << "65 bones: not on the GPU";
    EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 1) << "65 bones: on the CPU";
    EXPECT_TRUE(Drawn(cpu, 1.0f, 1.75f)) << "65 bones: the slid tip";
    EXPECT_LE(LargestDifference(gpu, cpu), 2) << "the two draw the same arm in the same pose";
}

// ---------------------------------------------------------------------------
// GPU SKINNING IN THE SUN SHADOWS' DEPTH PASS (RaylibRenderBackend.hpp): a posed caster skinned in the depth shader of
// every cascade, as its lit draw is skinned in the lit shader.
// ---------------------------------------------------------------------------

namespace {

// THE SHADOWED PICTURE of the cases below: the picture above (the camera at (0.25, 1, 5), orthographic, 8 units across,
// column (x + 3.75) x 8 and row (5 - y) x 8), over a white wall in the plane z = -1 facing the camera, lit by a sun
// travelling (0.5, 0, -1) and an ambient of 0.1, with shadows in `cascades` cascades out to 20 along the view, their
// edges at `splits` where they fit (ShadowCascades::FarEdges). The view runs along -z from z = 5, so the wall lies 6
// along it and the arms, at z = 0, 5.
//
// A point of an arm at z = 0 throws its shadow along the sun to z = -1, one unit on: (0.5, 0, -1) x 1 -- half a unit
// to the right. So a caster drawn at x shadows the wall at its own shape moved (0.5, 0): at rest the arm (x -0.5..0.5,
// y 0..2) shadows x 0..1.
std::vector<BRITE::Color> ShadowedPicture(RaylibRenderBackend& backend, BRITE::ModelHandle wall,
                                          const std::vector<BRITE::ModelDrawCommand>& casters, int cascades = 1,
                                          std::array<float, 2> splits = {0.0f, 0.0f}) {
    BRITE::Camera3D camera{
        {0.25f, 1.0f, 5.0f}, {0.25f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 8.0f, BRITE::CameraProjection::Orthographic};
    const BRITE::TextureHandle target = backend.LoadRenderTexture(SIZE, SIZE);
    BRITE::RenderPass pass;
    pass.TargetFramebuffer = target;
    pass.ClearColor = {0, 0, 0, 255};
    pass.Camera3DPtr = &camera;
    BRITE::Light sun;
    sun.Type = BRITE::LightType::Directional;
    sun.Direction = {0.5f, 0.0f, -1.0f};
    pass.Lights = {sun};
    pass.AmbientIntensity = 0.1f;
    pass.Shadows.Enabled = true;
    pass.Shadows.MapSize = 1024;
    pass.Shadows.Distance = 20.0f;
    pass.Shadows.Cascades = cascades;
    pass.Shadows.Splits[0] = splits[0];
    pass.Shadows.Splits[1] = splits[1];
    BRITE::ModelDrawCommand back{};
    back.Model = wall;
    back.Rotation = {0, 0, 0, 1};
    back.Scale = {1, 1, 1};
    pass.ModelCommands = {back};
    pass.ModelCommands.insert(pass.ModelCommands.end(), casters.begin(), casters.end());
    backend.SubmitRenderPass(pass);
    int width = 0, height = 0;
    std::vector<BRITE::Color> pixels;
    EXPECT_TRUE(backend.ReadRenderTexture(target, width, height, pixels));
    backend.UnloadRenderTexture(target);
    return pixels;
}

// The wall: 12 x 10 in the plane z = -1, facing +z.
BRITE::ModelHandle LoadWall(RaylibRenderBackend& backend) {
    BRITE::MeshData wallMesh;
    wallMesh.Positions = {{-6, -4, -1}, {6, -4, -1}, {6, 6, -1}, {-6, 6, -1}};
    wallMesh.Normals.assign(4, {0, 0, 1});
    wallMesh.Indices = {0, 1, 2, 0, 2, 3};
    return backend.LoadModelFromMesh(wallMesh);
}

// A lit caster at x, seen from both sides, in a pose.
BRITE::ModelDrawCommand Caster(BRITE::ModelHandle model, float x, BRITE::ModelPose pose = {}) {
    BRITE::ModelDrawCommand draw{};
    draw.Model = model;
    draw.Material.DoubleSided = true;
    draw.Position = {x, 0.0f, 0.0f};
    draw.Rotation = {0, 0, 0, 1};
    draw.Scale = {1, 1, 1};
    draw.Pose = std::move(pose);
    return draw;
}

// The red of the pixel under world (x, y).
int RedAt(const std::vector<BRITE::Color>& pixels, float x, float y) {
    const int column = static_cast<int>(std::floor((x + 3.75f) * 8.0f));
    const int row = static_cast<int>(std::floor((5.0f - y) * 8.0f));
    return static_cast<int>(pixels.at(static_cast<std::size_t>(row * SIZE + column)).r);
}

// Every line logged through the default logger while it lives, counted by what it says (as in
// ReflectionMultisampleTests).
class LogCapture {
  public:
    LogCapture() : m_sink(std::make_shared<spdlog::sinks::ostream_sink_mt>(m_lines)) {
        spdlog::default_logger()->sinks().push_back(m_sink);
    }
    ~LogCapture() {
        auto& sinks = spdlog::default_logger()->sinks();
        sinks.erase(std::remove(sinks.begin(), sinks.end(), m_sink), sinks.end());
    }
    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;
    int Count(const std::string& text) {
        m_sink->flush();
        std::istringstream lines(m_lines.str());
        int count = 0;
        for (std::string line; std::getline(lines, line);)
            if (line.find(text) != std::string::npos)
                ++count;
        return count;
    }

  private:
    std::ostringstream m_lines; // before the sink, which writes into it
    std::shared_ptr<spdlog::sinks::ostream_sink_mt> m_sink;
};

// How many pixels differ by more than `levels` in any channel.
int Differing(const std::vector<BRITE::Color>& a, const std::vector<BRITE::Color>& b, int levels) {
    if (a.size() != b.size())
        return static_cast<int>(std::max(a.size(), b.size()));
    int differing = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
        differing += std::abs(a[i].r - b[i].r) > levels || std::abs(a[i].g - b[i].g) > levels ||
                     std::abs(a[i].b - b[i].b) > levels;
    return differing;
}

// THE TURNED TIP'S SHADOW, worked by hand. MovedAndTurned (above) at x = 0 puts the upper square at v5 (0, 0.5),
// v3 (0.75, 0.75), v2 (1.25, 1.25), v4 (0, 1.5), and the lower at v0 (0.5, 0), v1 (1.5, 0), v2, v3. Moved (0.5, 0)
// onto the wall, the upper square's shadow is (0.5, 0.5), (1.25, 0.75), (1.75, 1.25), (0.5, 1.5); the lower's
// (1, 0), (2, 0), (1.75, 1.25), (1.25, 0.75).
//
// The pixel at column 42, row 30 -- x 1.5..1.625, y 1.125..1.25, its centre (1.5625, 1.1875) -- read at (1.55, 1.19):
//   in the upper square's shadow: at x = 1.5625 that shadow runs from its edge (1.25, 0.75)-(1.75, 1.25),
//     y = 0.75 + (1.5625 - 1.25) = 1.0625, up to its edge (0.5, 1.5)-(1.75, 1.25), y = 1.5 - 0.2 x 1.0625 = 1.2875;
//     1.1875 lies between, a tenth of a unit (most of a pixel) from either edge;
//   not under the arm itself: the posed arm's right edge v1-v2 at y = 1.1875 is at x = 1.5 - 0.25 x 0.95 = 1.2625;
//   not in the lower square's shadow, which at y = 1.1875 starts at x = 1.25 + 0.4375 = 1.6875;
//   and not in the arm's shadow at rest, which ends at x = 1.
// So that pixel of the wall is in shadow when the arm is posed, and in the sun when it is at rest. In the sun it takes
// the ambient and the sun's diffuse term, N.L = (0, 0, 1) . (-0.5, 0, 1) / sqrt(1.25) = 0.894; in shadow the ambient
// alone.
constexpr float TIP_SHADOW_X = 1.55f;
constexpr float TIP_SHADOW_Y = 1.19f;

} // namespace

// A POSED CASTER'S SHADOW FOLLOWS ITS POSE IN EVERY CASCADE, skinned on the GPU. Three cascades; three runs whose
// splits put the wall, 6 along the view, in each in turn:
//   splits 8, 12  -> far edges 8, 12, 20: the wall (6) in cascade 0;
//   splits 3, 12  -> 3, 12, 20: in cascade 1;
//   splits 2, 4   -> 2, 4, 20: in cascade 2.
// In each, the arm posed MovedAndTurned shadows the wall at (1.55, 1.19) (worked above) and the arm at rest does not;
// and the whole picture, shadow and all, is the one a plain model of exactly the posed geometry (read back by the CPU
// skinner, ReadPosedModelMeshes) draws, within 2 levels in every channel of every pixel. A skinned caster reaches every
// cascade, so the depth pass draws it into all three -- three draws on the GPU, and no skinning on the CPU at all: the
// lit draw takes the bones the depth pass worked out (the same draw, the same pass).
//
// Mutations: the depth pass left unskinned (posed casters drawn by the plain depth shader from the bound geometry) ->
// the rest shadow in every run, red; the skinned depth shader used for cascade 0 alone -> the runs with the wall in
// cascades 1 and 2 red.
TEST_F(SkeletalAnimationTest, APosedCastersShadowFollowsItsPoseInEveryCascade) {
    const BRITE::ModelHandle arm = Arm();
    std::vector<BRITE::MeshData> posed;
    ASSERT_TRUE(m_backend.ReadPosedModelMeshes(arm, MovedAndTurned(), posed));
    ASSERT_EQ(posed.size(), 1u);
    const BRITE::ModelHandle still = m_backend.LoadModelFromMesh(posed[0]);
    ASSERT_NE(still, BRITE::NullModelHandle);
    m_models.push_back(still);
    const BRITE::ModelHandle wall = LoadWall(m_backend);
    m_models.push_back(wall);

    const std::array<std::pair<std::array<float, 2>, float>, 3> runs = {
        {{{8.0f, 12.0f}, 8.0f}, {{3.0f, 12.0f}, 3.0f}, {{2.0f, 4.0f}, 2.0f}}};
    for (int run = 0; run < 3; ++run) {
        const auto& [splits, firstEdge] = runs[static_cast<std::size_t>(run)];
        const std::vector<BRITE::Color> rest = ShadowedPicture(m_backend, wall, {Caster(arm, 0.0f)}, 3, splits);
        const std::vector<BRITE::Color> skinned =
            ShadowedPicture(m_backend, wall, {Caster(arm, 0.0f, MovedAndTurned())}, 3, splits);
        const auto& cascades = m_backend.LastShadowCascades();
        ASSERT_EQ(cascades.size(), 3u);
        EXPECT_FLOAT_EQ(cascades[0].FarEdge, firstEdge) << "run " << run;
        EXPECT_EQ(m_backend.LastPassGpuSkinnedShadowDraws(), 3) << "run " << run << ": one draw a cascade";
        EXPECT_EQ(m_backend.LastPassGpuSkinnedDraws(), 1) << "run " << run;
        EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 0) << "run " << run << ": nothing skinned on the CPU";
        const std::vector<BRITE::Color> plain = ShadowedPicture(m_backend, wall, {Caster(still, 0.0f)}, 3, splits);
        EXPECT_LT(RedAt(skinned, TIP_SHADOW_X, TIP_SHADOW_Y) + 30, RedAt(rest, TIP_SHADOW_X, TIP_SHADOW_Y))
            << "run " << run << ": the turned tip's shadow, where the rest arm throws none";
        EXPECT_EQ(Differing(skinned, plain, 2), 0) << "run " << run;
        EXPECT_GT(Differing(skinned, rest, 2), 20) << "run " << run;
    }
}

// THE GPU SHADOW IS THE CPU SKINNER'S. The arm drawn by this backend and by one whose device refuses the skinned
// shaders -- which skins on the CPU, as every posed caster was before -- in two cascades with the wall in the second
// (split 3: far edges 3, 20), in three poses: moved and turned, a blend of two clips at their own times, one clip.
//
// TOLERANCE: 2 levels in any channel of any pixel, as for the lit draw (APosedDrawIsSkinnedOnTheGpuAsTheCpuSkinsIt):
// the two depth passes rasterise the same triangles whose vertices differ by the rounding of two float evaluations of
// the same sums, a few parts in a million of a unit, against a shadow map texel of about a hundredth of a unit.
//
// Mutation: the bone matrices not sent to the depth shader -> every bone matrix zero, the arm casts from a point: no
// tip shadow, red.
TEST_F(SkeletalAnimationTest, AShadowSkinnedOnTheGpuIsTheShadowTheCpuSkinnerCasts) {
    const BRITE::ModelHandle arm = Arm();
    const BRITE::ModelHandle wall = LoadWall(m_backend);
    m_models.push_back(wall);
    RaylibRenderBackend cpu;
    cpu.RefuseGpuSkinningForTest();
    const BRITE::ModelHandle onCpu =
        cpu.LoadModel(WriteSkinnedGltf(m_folder, "arm_cpu", ArmJoints(), ArmClips()).c_str());
    ASSERT_NE(onCpu, BRITE::NullModelHandle);
    const BRITE::ModelHandle cpuWall = LoadWall(cpu);
    // A first pass, so the refusing device has refused before the passes compared below.
    Picture({Draw(onCpu, 0.0f, MovedAndTurned())}, {}, &cpu);
    ASSERT_FALSE(cpu.ModelSkinsOnGpu(onCpu));

    const std::vector<std::pair<const char*, BRITE::ModelPose>> poses = {
        {"moved and turned", MovedAndTurned()},
        {"a blend", BRITE::ModelPose::FromBlend({SLIDE, 0.5f}, {LIFT, 0.25f}, 0.25f)},
        {"one clip", BRITE::ModelPose::FromClip(SLIDE, 1.0f)},
    };
    const std::vector<BRITE::Color> rest = ShadowedPicture(m_backend, wall, {Caster(arm, 0.0f)}, 2, {3.0f, 0.0f});
    for (const auto& [name, pose] : poses) {
        const std::vector<BRITE::Color> gpuPicture =
            ShadowedPicture(m_backend, wall, {Caster(arm, 0.0f, pose)}, 2, {3.0f, 0.0f});
        EXPECT_EQ(m_backend.LastPassGpuSkinnedShadowDraws(), 2) << name << ": skinned on the GPU, both cascades";
        EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 0) << name;
        const std::vector<BRITE::Color> cpuPicture =
            ShadowedPicture(cpu, cpuWall, {Caster(onCpu, 0.0f, pose)}, 2, {3.0f, 0.0f});
        EXPECT_EQ(cpu.LastPassGpuSkinnedShadowDraws(), 0) << name << ": the refusing device skins on the CPU";
        EXPECT_EQ(cpu.LastPassCpuSkinnings(), 1) << name << ": once, for its shadow and its lit draw";
        EXPECT_GT(Differing(cpuPicture, rest, 2), 20) << name << ": the pose shows";
        EXPECT_LE(LargestDifference(gpuPicture, cpuPicture), 2) << name;
    }
    cpu.UnloadModel(onCpu);
    cpu.UnloadModel(cpuWall);
}

// A CASTER'S POSE STAYS WITH ITS SHADOW: two posed draws of the one arm in one pass each cast the shadow of their own
// pose, and the next pass's draw casts its own and not the last pass's. Each is compared with plain models of exactly
// its posed geometry (ReadPosedModelMeshes) drawn the same way, within 2 levels in every pixel.
//
//   draw 1 at x = -2, MovedAndTurned: the arm (worked above, at x = 0 over x 0..1.5) over x -2..-0.5, its shadow
//   -1.5..0; draw 2 at x = 1.5, "slide" at 1 s: tip moved (1, 0), the arm over x 1..3 (v0 -0.5 + 1.5, v4 0.5 + 1 +
//   1.5), its shadow 1.5..3.5. The two shadows lie apart, and neither arm stands in the other's.
//
// Mutation: the bones sent to the depth shader once a pass, for its first posed caster (not again for another draw)
// -> draw 2 casts draw 1's pose, red.
TEST_F(SkeletalAnimationTest, AShadowsPoseDoesNotLeakIntoTheNextCaster) {
    const BRITE::ModelHandle arm = Arm();
    const BRITE::ModelPose slide = BRITE::ModelPose::FromClip(SLIDE, 1.0f);
    auto stillOf = [&](const BRITE::ModelPose& pose) {
        std::vector<BRITE::MeshData> posed;
        EXPECT_TRUE(m_backend.ReadPosedModelMeshes(arm, pose, posed));
        const BRITE::ModelHandle still = m_backend.LoadModelFromMesh(posed.at(0));
        m_models.push_back(still);
        return still;
    };
    const BRITE::ModelHandle stillTurned = stillOf(MovedAndTurned());
    const BRITE::ModelHandle stillSlid = stillOf(slide);
    const BRITE::ModelHandle wall = LoadWall(m_backend);
    m_models.push_back(wall);

    const std::vector<BRITE::Color> samePass =
        ShadowedPicture(m_backend, wall, {Caster(arm, -2.0f, MovedAndTurned()), Caster(arm, 1.5f, slide)}, 2);
    EXPECT_EQ(m_backend.LastPassGpuSkinnedShadowDraws(), 4) << "two casters, two cascades";
    EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 0);
    const std::vector<BRITE::Color> samePassPlain =
        ShadowedPicture(m_backend, wall, {Caster(stillTurned, -2.0f), Caster(stillSlid, 1.5f)}, 2);
    EXPECT_EQ(Differing(samePass, samePassPlain, 2), 0) << "each draw casts its own pose";

    const std::vector<BRITE::Color> nextPass = ShadowedPicture(m_backend, wall, {Caster(arm, 1.5f, slide)}, 2);
    const std::vector<BRITE::Color> nextPassPlain = ShadowedPicture(m_backend, wall, {Caster(stillSlid, 1.5f)}, 2);
    EXPECT_EQ(Differing(nextPass, nextPassPlain, 2), 0) << "the next pass's caster casts its own pose";
    const std::vector<BRITE::Color> nextRest = ShadowedPicture(m_backend, wall, {Caster(arm, 1.5f)}, 2);
    EXPECT_GT(Differing(nextPass, nextRest, 2), 20) << "the slide shows";
}

// A CASTER WITH NO SKIN casts exactly as before: by the same plain depth program, whatever skinned casters come before
// it. A square 1 across at x = 2.5 (x 2..3, y 0..1) shadows the wall at x 2.5..3.5 beside itself; drawn alone, and
// after the arm posed at x = -2.5 (all of it, and its shadow, left of x = 0), the right half of the picture (x from
// 0.75, columns 36 to 63, as in AModelWithNoSkinIsDrawnByTheSameProgramAfterASkinnedOne) is the same, bit for bit, in
// two cascades. (The plain program's source is the base's token for token; the skinned variant alone holds the bones.)
//
// Mutation: the plain depth program not put back after a skinned caster -> the square is drawn into the map by the
// skinned one, its vertices sent to bone 1 of the arm's last pose by the attribute default (0, 0, 0, 1): its shadow
// moves, red.
TEST_F(SkeletalAnimationTest, ACasterWithNoSkinCastsAsBeforeAfterASkinnedOne) {
    const BRITE::ModelHandle arm = Arm();
    BRITE::MeshData square;
    square.Positions = {{-0.5f, 0.0f, 0.0f}, {0.5f, 0.0f, 0.0f}, {0.5f, 1.0f, 0.0f}, {-0.5f, 1.0f, 0.0f}};
    square.Normals.assign(4, {0.0f, 0.0f, 1.0f});
    square.Indices = {0, 1, 2, 0, 2, 3};
    const BRITE::ModelHandle plain = m_backend.LoadModelFromMesh(square);
    ASSERT_NE(plain, BRITE::NullModelHandle);
    m_models.push_back(plain);
    const BRITE::ModelHandle wall = LoadWall(m_backend);
    m_models.push_back(wall);

    const std::vector<BRITE::Color> alone = ShadowedPicture(m_backend, wall, {Caster(plain, 2.5f)}, 2);
    const std::vector<BRITE::Color> after = ShadowedPicture(
        m_backend, wall, {Caster(arm, -2.5f, BRITE::ModelPose::FromClip(LIFT, 0.5f)), Caster(plain, 2.5f)}, 2);
    EXPECT_EQ(m_backend.LastPassGpuSkinnedShadowDraws(), 2);
    EXPECT_LT(RedAt(alone, 3.25f, 0.5f) + 30, RedAt(alone, 3.25f, 1.5f)) << "the square's shadow, below its top";
    int differing = 0;
    for (int row = 0; row < SIZE; ++row)
        for (int column = 36; column < SIZE; ++column) {
            const BRITE::Color a = alone[static_cast<std::size_t>(row * SIZE + column)];
            const BRITE::Color b = after[static_cast<std::size_t>(row * SIZE + column)];
            differing += a.r != b.r || a.g != b.g || a.b != b.b || a.a != b.a;
        }
    EXPECT_EQ(differing, 0) << "pixels of the square and its shadow a skinned caster before it changed";
}

// THE BONE CAP IN THE DEPTH PASS. The depth shader's skinned variant holds the same 64 bones as the lit shader's --
// boneRows[0] to boneRows[191], no boneRows[192]. The 64-bone arm (ArmBelow, AModelOverTheBoneCapIsSkinnedOnTheCpu)
// casts its slid tip's shadow skinned on the GPU, one draw a cascade; the 65-bone one is skinned on the CPU -- once,
// for both its cascades and its lit draw -- and draws the same picture.
//
//   "slide" at 1 s moves tip (1, 0): the upper square over x 0..1 at y 1 and 0.5..1.5 at y 2. Its shadow on the wall,
//   moved (0.5, 0): at y = 1.75 the square spans x 0.375..1.375, its shadow 0.875..1.875 -- so the wall at (1.6, 1.75)
//   is in the slid tip's shadow, beyond the arm itself, and in the sun under the arm at rest (whose shadow ends at 1).
//
// Mutation: the cap not checked (every skin on the GPU) -> the 65-bone model is skinned in the depth shader, whose
// array has no bone 64: tip's vertices are taken by root, which the slide does not move -- no shadow of the slid tip,
// and it reads as skinned on the GPU, red.
TEST_F(SkeletalAnimationTest, ACasterOverTheBoneCapIsSkinnedOnTheCpuForItsShadow) {
    EXPECT_TRUE(m_backend.SkinnedDepthVariantHasUniform("boneRows[191]")) << "the last row of bone 63";
    EXPECT_FALSE(m_backend.SkinnedDepthVariantHasUniform("boneRows[192]")) << "there is no bone 64";
    auto load = [&](const char* name, int fillers) {
        const BRITE::ModelHandle model =
            m_backend.LoadModel(WriteSkinnedGltf(m_folder, name, ArmBelow(fillers), SlideOfTip(fillers + 1),
                                                 static_cast<unsigned char>(fillers))
                                    .c_str());
        EXPECT_NE(model, BRITE::NullModelHandle);
        m_models.push_back(model);
        return model;
    };
    const BRITE::ModelHandle atCap = load("cap64", 62);
    const BRITE::ModelHandle overCap = load("cap65", 63);
    const BRITE::ModelHandle wall = LoadWall(m_backend);
    m_models.push_back(wall);

    const std::vector<BRITE::Color> rest = ShadowedPicture(m_backend, wall, {Caster(atCap, 0.0f)}, 2);
    const std::vector<BRITE::Color> gpu =
        ShadowedPicture(m_backend, wall, {Caster(atCap, 0.0f, BRITE::ModelPose::FromClip(0, 1.0f))}, 2);
    EXPECT_EQ(m_backend.LastPassGpuSkinnedShadowDraws(), 2) << "64 bones: on the GPU, both cascades";
    EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 0);
    EXPECT_LT(RedAt(gpu, 1.6f, 1.75f) + 30, RedAt(rest, 1.6f, 1.75f)) << "64 bones: the slid tip's shadow";

    const std::vector<BRITE::Color> cpu =
        ShadowedPicture(m_backend, wall, {Caster(overCap, 0.0f, BRITE::ModelPose::FromClip(0, 1.0f))}, 2);
    EXPECT_EQ(m_backend.LastPassGpuSkinnedShadowDraws(), 0) << "65 bones: not on the GPU";
    EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 1) << "65 bones: on the CPU, once";
    EXPECT_LE(LargestDifference(gpu, cpu), 2) << "the two cast the same shadow";
}

// A REFUSAL OF THE SKINNING BESIDE SHADOWS ALONE costs only the passes with those shadows: on a device that compiles
// the lit shader's skinned variant without shadows but refuses it with them, a posed draw in a shadowed pass is skinned
// on the CPU -- its shadow still on the GPU, its picture the same as this backend's within 2 levels -- and a pass
// without shadows still skins on the GPU.
//
// Mutation: any refusal of the lit shader's skinned variant taken as the device refusing skinning -> the pass without
// shadows skins on the CPU, red.
TEST_F(SkeletalAnimationTest, ARefusalBesideShadowsAloneKeepsTheOtherPassesOnTheGpu) {
    const BRITE::ModelHandle arm = Arm();
    const BRITE::ModelHandle wall = LoadWall(m_backend);
    m_models.push_back(wall);
    RaylibRenderBackend refusing;
    refusing.RefuseShadowedGpuSkinningForTest();
    const BRITE::ModelHandle refusingArm =
        refusing.LoadModel(WriteSkinnedGltf(m_folder, "arm_refusing", ArmJoints(), ArmClips()).c_str());
    ASSERT_NE(refusingArm, BRITE::NullModelHandle);
    const BRITE::ModelHandle refusingWall = LoadWall(refusing);

    const std::vector<BRITE::Color> expected =
        ShadowedPicture(m_backend, wall, {Caster(arm, 0.0f, MovedAndTurned())}, 2);
    const std::vector<BRITE::Color> shadowed =
        ShadowedPicture(refusing, refusingWall, {Caster(refusingArm, 0.0f, MovedAndTurned())}, 2);
    EXPECT_EQ(refusing.LastPassGpuSkinnedDraws(), 0) << "the lit draw beside the shadows: on the CPU";
    EXPECT_EQ(refusing.LastPassGpuSkinnedShadowDraws(), 2) << "its shadow: on the GPU";
    EXPECT_LE(LargestDifference(shadowed, expected), 2);
    EXPECT_TRUE(refusing.ModelSkinsOnGpu(refusingArm)) << "the device skins on the GPU where it can";

    Picture({Draw(refusingArm, 0.0f, MovedAndTurned())}, {}, &refusing);
    EXPECT_EQ(refusing.LastPassGpuSkinnedDraws(), 1) << "a pass without shadows: on the GPU";
    EXPECT_EQ(refusing.LastPassCpuSkinnings(), 0);
    refusing.UnloadModel(refusingArm);
    refusing.UnloadModel(refusingWall);
}

// A PLANAR REFLECTION'S DRAWS KEEP THEIR OWN POSES, shadows on. The reflection draws the pass's list without its
// reflecting draws, so a command sits at another index there; the poses the depth pass worked out are known by the
// pass's indices, and must never be taken for the mirrored list's.
//
// The pass, under a camera at (0, 2, 6) looking at the origin over a plane at y = 0 that reflects (the planar
// reflection, ReflectionSettings), a sun casting: command 0 the arm turned (MovedAndTurned with root at rest), lit and
// reflecting -- a planar reader, and the one caster; command 1 the arm slid ("slide" at 1 s), unlit (an unlit draw
// casts nothing); command 2 the arm lifted ("lift" at 0.5 s), unlit. The mirrored list is commands 1 and 2, at its
// indices 0 and 1: the depth pass worked out command 0's pose, and the mirrored list's draw 0 is command 1. The
// reflection is read back (ReadLastPlanarReflection) and compared with the same pass of plain models of each posed
// geometry, within 2 levels: on this backend and on one that skins on the CPU (whose cache had the same flaw).
//
// Mutation: the mirrored list drawn under the pass's own list serial (no bump before it) -> the mirrored list's draw 0
// takes the depth pass's pose for command 0: the reflected slide shows the turn, red on both backends.
TEST_F(SkeletalAnimationTest, AReflectionsDrawsKeepTheirOwnPosesBesideTheShadows) {
    BRITE::ModelPose turned = MovedAndTurned();
    turned.Bones[0].Translation = {0.0f, 0.5f, 0.0f};
    const BRITE::ModelPose slide = BRITE::ModelPose::FromClip(SLIDE, 1.0f);
    const BRITE::ModelPose lift = BRITE::ModelPose::FromClip(LIFT, 0.5f);

    auto reflection = [&](RaylibRenderBackend& backend, const std::array<BRITE::ModelHandle, 3>& models, bool posed) {
        BRITE::Camera3D camera{{0, 2, 6}, {0, 0, 0}, {0, 1, 0}, 45.0f, BRITE::CameraProjection::Perspective};
        const BRITE::TextureHandle target = backend.LoadRenderTexture(SIZE, SIZE);
        BRITE::RenderPass pass;
        pass.TargetFramebuffer = target;
        pass.ClearColor = {0, 0, 0, 255};
        pass.Camera3DPtr = &camera;
        BRITE::Light sun;
        sun.Type = BRITE::LightType::Directional;
        sun.Direction = {0.5f, -1.0f, -1.0f};
        pass.Lights = {sun};
        pass.AmbientIntensity = 0.1f;
        pass.Shadows.Enabled = true;
        pass.Shadows.MapSize = 512;
        pass.Shadows.Distance = 20.0f;
        pass.Reflections.Planar = true;
        pass.Reflections.PlaneHeight = 0.0f;
        pass.Reflections.Resolution = 1.0f;
        BRITE::ModelDrawCommand reader = Caster(models[0], -2.0f, posed ? turned : BRITE::ModelPose{});
        reader.Position.z = -2.0f;
        reader.Material.Reflection = BRITE::ReflectionMode::Planar;
        BRITE::ModelDrawCommand slid = Draw(models[1], 0.0f, posed ? slide : BRITE::ModelPose{});
        slid.Position.z = -2.0f;
        BRITE::ModelDrawCommand lifted = Draw(models[2], 1.5f, posed ? lift : BRITE::ModelPose{});
        lifted.Position.z = -2.0f;
        pass.ModelCommands = {reader, slid, lifted};
        backend.SubmitRenderPass(pass);
        int width = 0, height = 0;
        std::vector<float> rgba;
        EXPECT_TRUE(backend.ReadLastPlanarReflection(width, height, rgba));
        backend.UnloadRenderTexture(target);
        std::vector<BRITE::Color> pixels(rgba.size() / 4);
        for (std::size_t i = 0; i < pixels.size(); ++i)
            pixels[i] = {static_cast<unsigned char>(std::lround(std::clamp(rgba[i * 4 + 0], 0.0f, 1.0f) * 255.0f)),
                         static_cast<unsigned char>(std::lround(std::clamp(rgba[i * 4 + 1], 0.0f, 1.0f) * 255.0f)),
                         static_cast<unsigned char>(std::lround(std::clamp(rgba[i * 4 + 2], 0.0f, 1.0f) * 255.0f)),
                         255};
        return pixels;
    };

    RaylibRenderBackend cpu;
    cpu.RefuseGpuSkinningForTest();
    for (RaylibRenderBackend* backend : {&m_backend, &cpu}) {
        const char* which = backend == &m_backend ? "GPU" : "CPU";
        const BRITE::ModelHandle arm = backend->LoadModel(
            WriteSkinnedGltf(m_folder, std::string("arm_") + which, ArmJoints(), ArmClips()).c_str());
        ASSERT_NE(arm, BRITE::NullModelHandle);
        // A first posed pass, so the device that refuses the skinned shaders has refused before the passes compared.
        Picture({Draw(arm, 0.0f, slide)}, {}, backend);
        std::array<BRITE::ModelHandle, 3> stills{};
        const BRITE::ModelPose poses[3] = {turned, slide, lift};
        for (int i = 0; i < 3; ++i) {
            std::vector<BRITE::MeshData> posed;
            ASSERT_TRUE(backend->ReadPosedModelMeshes(arm, poses[i], posed));
            stills[static_cast<std::size_t>(i)] = backend->LoadModelFromMesh(posed.at(0));
        }
        const std::vector<BRITE::Color> skinned = reflection(*backend, {arm, arm, arm}, true);
        const std::vector<BRITE::Color> plain = reflection(*backend, stills, false);
        const std::vector<BRITE::Color> rest = reflection(*backend, {arm, arm, arm}, false);
        EXPECT_FALSE(backend->LastShadowCascades().empty()) << which << ": the shadows are drawn";
        EXPECT_GT(Covered(plain), 20) << which << ": the arms are in the reflection";
        EXPECT_GT(Differing(plain, rest, 2), 10) << which << ": the poses show in the reflection";
        EXPECT_LE(LargestDifference(skinned, plain), 2) << which << ": each reflected draw in its own pose";
        backend->UnloadModel(arm);
        for (const BRITE::ModelHandle still : stills)
            backend->UnloadModel(still);
    }
}

// A REFUSAL OF THE DEPTH SHADER'S SKINNED VARIANT ALONE costs the shadows alone: on a device that compiles the lit
// shader's skinned variants but refuses the depth shader's, a posed caster's shadow is skinned on the CPU -- once, for
// both cascades -- and its lit draw, putting the bound geometry back first, is still skinned on the GPU. On the pass
// that finds the refusal and on the next alike: the turned tip's shadow (worked above, TIP_SHADOW_X/Y) is there, and
// the picture is this backend's within 2 levels (the tolerance of AShadowSkinnedOnTheGpuIsTheShadowTheCpuSkinnerCasts:
// the same triangles from two float evaluations of the same sums).
//
// Mutation: the depth shader's refusal taken as the device refusing skinning (m_gpuSkinningRefused set) -> the lit
// draw skinned on the CPU too, red.
TEST_F(SkeletalAnimationTest, ARefusedSkinnedDepthShaderCostsTheShadowsAlone) {
    const BRITE::ModelHandle arm = Arm();
    const BRITE::ModelHandle wall = LoadWall(m_backend);
    m_models.push_back(wall);
    RaylibRenderBackend refusing;
    refusing.RefuseSkinnedDepthForTest();
    const BRITE::ModelHandle refusingArm =
        refusing.LoadModel(WriteSkinnedGltf(m_folder, "arm_depth_refused", ArmJoints(), ArmClips()).c_str());
    ASSERT_NE(refusingArm, BRITE::NullModelHandle);
    const BRITE::ModelHandle refusingWall = LoadWall(refusing);

    const std::vector<BRITE::Color> expected =
        ShadowedPicture(m_backend, wall, {Caster(arm, 0.0f, MovedAndTurned())}, 2);
    EXPECT_EQ(m_backend.LastPassGpuSkinnedShadowDraws(), 2);
    const std::vector<BRITE::Color> rest = ShadowedPicture(refusing, refusingWall, {Caster(refusingArm, 0.0f)}, 2);
    for (int pass = 0; pass < 2; ++pass) {
        const std::vector<BRITE::Color> shadowed =
            ShadowedPicture(refusing, refusingWall, {Caster(refusingArm, 0.0f, MovedAndTurned())}, 2);
        EXPECT_EQ(refusing.LastPassGpuSkinnedShadowDraws(), 0) << "pass " << pass << ": its shadow on the CPU";
        EXPECT_EQ(refusing.LastPassGpuSkinnedDraws(), 1) << "pass " << pass << ": its lit draw on the GPU";
        EXPECT_EQ(refusing.LastPassCpuSkinnings(), 1) << "pass " << pass << ": once, for both cascades";
        EXPECT_LT(RedAt(shadowed, TIP_SHADOW_X, TIP_SHADOW_Y) + 30, RedAt(rest, TIP_SHADOW_X, TIP_SHADOW_Y))
            << "pass " << pass << ": the turned tip's shadow";
        EXPECT_LE(LargestDifference(shadowed, expected), 2) << "pass " << pass;
    }
    EXPECT_TRUE(refusing.ModelSkinsOnGpu(refusingArm));
    refusing.UnloadModel(refusingArm);
    refusing.UnloadModel(refusingWall);
}

// A REFUSAL BESIDE SHADOWS, ONCE KNOWN, SENDS THEIR SHADOWS TO THE CPU TOO. On a device that refuses the lit shader's
// skinned variant beside shadows (ARefusalBesideShadowsAloneKeepsTheOtherPassesOnTheGpu), the pass that finds the
// refusal has skinned its caster's shadow on the GPU already (two draws) and its lit draw on the CPU. From the next
// pass with the same shadows on, the lit draw is known to go to the CPU, so the shadow goes there with it: no bones
// worked out, no GPU draw, one CPU pose kept for the depth pass and the lit draw -- not a pose, then the buffers put
// back at rest for bones, then a pose again. The picture stays this backend's within 2 levels. Shadows the device has
// not yet refused (three cascades rather than two) still try the GPU for their shadow: three draws.
//
// Mutations: the depth pass ignoring the known refusal -> two GPU shadow draws on the second pass, red; the lit draw
// ignoring it (bones worked out, the buffers put back at rest, then posed again on the CPU) -> two CPU skinnings, red.
TEST_F(SkeletalAnimationTest, AKnownRefusalBesideShadowsSkinsTheirShadowsOnTheCpuToo) {
    const BRITE::ModelHandle arm = Arm();
    const BRITE::ModelHandle wall = LoadWall(m_backend);
    m_models.push_back(wall);
    RaylibRenderBackend refusing;
    refusing.RefuseShadowedGpuSkinningForTest();
    const BRITE::ModelHandle refusingArm =
        refusing.LoadModel(WriteSkinnedGltf(m_folder, "arm_shadow_refused", ArmJoints(), ArmClips()).c_str());
    ASSERT_NE(refusingArm, BRITE::NullModelHandle);
    const BRITE::ModelHandle refusingWall = LoadWall(refusing);

    const std::vector<BRITE::Color> expected =
        ShadowedPicture(m_backend, wall, {Caster(arm, 0.0f, MovedAndTurned())}, 2);
    ShadowedPicture(refusing, refusingWall, {Caster(refusingArm, 0.0f, MovedAndTurned())}, 2);
    EXPECT_EQ(refusing.LastPassGpuSkinnedShadowDraws(), 2) << "the pass that finds the refusal";
    EXPECT_EQ(refusing.LastPassGpuSkinnedDraws(), 0);
    EXPECT_EQ(refusing.LastPassCpuSkinnings(), 1);

    const std::vector<BRITE::Color> known =
        ShadowedPicture(refusing, refusingWall, {Caster(refusingArm, 0.0f, MovedAndTurned())}, 2);
    EXPECT_EQ(refusing.LastPassGpuSkinnedShadowDraws(), 0) << "known: the shadow on the CPU with the lit draw";
    EXPECT_EQ(refusing.LastPassGpuSkinnedDraws(), 0);
    EXPECT_EQ(refusing.LastPassCpuSkinnings(), 1) << "one pose for the depth pass and the lit draw";
    EXPECT_LE(LargestDifference(known, expected), 2);

    ShadowedPicture(refusing, refusingWall, {Caster(refusingArm, 0.0f, MovedAndTurned())}, 3, {8.0f, 12.0f});
    EXPECT_EQ(refusing.LastPassGpuSkinnedShadowDraws(), 3) << "three cascades: not refused yet, tried on the GPU";
    EXPECT_EQ(refusing.LastPassGpuSkinnedDraws(), 0);
    refusing.UnloadModel(refusingArm);
    refusing.UnloadModel(refusingWall);
}

// A REFUSAL OF THE SKINNING ITSELF IS LOGGED ONCE, though a shadowed pass finds it by asking for the skinned variant
// with shadows, which asks for the one without them in turn: the line is said by the one without, not again by the
// one with, nor by any later pass.
// Mutation: the variant with shadows saying it as well -> two lines, red.
TEST_F(SkeletalAnimationTest, ARefusalOfTheSkinningIsLoggedOnce) {
    RaylibRenderBackend cpu;
    cpu.RefuseGpuSkinningForTest();
    const BRITE::ModelHandle onCpu =
        cpu.LoadModel(WriteSkinnedGltf(m_folder, "arm_logged", ArmJoints(), ArmClips()).c_str());
    ASSERT_NE(onCpu, BRITE::NullModelHandle);
    const BRITE::ModelHandle cpuWall = LoadWall(cpu);
    LogCapture log;
    for (int pass = 0; pass < 2; ++pass)
        ShadowedPicture(cpu, cpuWall, {Caster(onCpu, 0.0f, MovedAndTurned())}, 2);
    EXPECT_FALSE(cpu.ModelSkinsOnGpu(onCpu));
    EXPECT_EQ(log.Count("the lit shader's skinned variant was refused"), 1);
    cpu.UnloadModel(onCpu);
    cpu.UnloadModel(cpuWall);
}

// ---------------------------------------------------------------------------
// GPU SKINNING IN MOTION BLUR'S VELOCITY DRAW (RaylibRenderBackend.hpp): a posed draw's motion written from the
// vertices the velocity shader skins, as its lit draw's are.
// ---------------------------------------------------------------------------

namespace {

// THE MOTION of the cases below: the picture above (the camera at (0.25, 1, 5), orthographic, 8 units across on 64
// pixels: column (x + 3.75) x 8, row (5 - y) x 8 from the top) drawn with motion blur on -- shutter 1, the longest
// streak 32 pixels (no motion here is longer), one sample a pixel -- under a camera that did not move. Read back
// (ReadLastMotionVectors) bottom row first, four floats a pixel: x and y in pixels, +y up; 1 in the third for an exempt
// pixel. A pixel no moving draw writes takes the camera's motion, none.
//
// A point at x moves 8 pixels for each unit it moves (ndc (x - 0.25) / 4, times a half, times 64), along y alike.
std::vector<float> BlurredMotion(RaylibRenderBackend& backend, const std::vector<BRITE::ModelDrawCommand>& draws) {
    BRITE::Camera3D camera{
        {0.25f, 1.0f, 5.0f}, {0.25f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, 8.0f, BRITE::CameraProjection::Orthographic};
    const BRITE::TextureHandle target = backend.LoadRenderTexture(SIZE, SIZE);
    BRITE::RenderPass pass;
    pass.TargetFramebuffer = target;
    pass.ClearColor = {0, 0, 0, 255};
    pass.Camera3DPtr = &camera;
    pass.ModelCommands = draws;
    pass.Post.Samples = 1;
    pass.Post.MotionBlur.Enabled = true;
    pass.Post.MotionBlur.Shutter = 1.0f;
    pass.Post.MotionBlur.MaxLength = 32.0f;
    pass.Post.MotionBlur.PreviousCamera = camera;
    backend.SubmitRenderPass(pass);
    int width = 0, height = 0;
    std::vector<float> rgba;
    EXPECT_TRUE(backend.ReadLastMotionVectors(width, height, rgba));
    EXPECT_EQ(width * height, SIZE * SIZE);
    backend.UnloadRenderTexture(target);
    if (rgba.size() != static_cast<std::size_t>(SIZE * SIZE * 4))
        rgba.assign(static_cast<std::size_t>(SIZE * SIZE * 4), 1e9f);
    return rgba;
}

// The motion of the pixel under world (x, y), and the index of its first float.
std::size_t MotionIndex(float x, float y) {
    const int column = static_cast<int>(std::floor((x + 3.75f) * 8.0f));
    const int rowFromTop = static_cast<int>(std::floor((5.0f - y) * 8.0f));
    return static_cast<std::size_t>((SIZE - 1 - rowFromTop) * SIZE + column) * 4;
}
void ExpectMotion(const std::vector<float>& motion, float x, float y, float expectedX, float expectedY,
                  const std::string& what) {
    const std::size_t i = MotionIndex(x, y);
    EXPECT_NEAR(motion[i], expectedX, 0.05f) << what << " (x)";
    EXPECT_NEAR(motion[i + 1], expectedY, 0.05f) << what << " (y)";
}
// How many pixels moved more than half a pixel.
int Moving(const std::vector<float>& motion) {
    int moving = 0;
    for (std::size_t i = 0; i + 1 < motion.size(); i += 4)
        moving += std::hypot(motion[i], motion[i + 1]) > 0.5f ? 1 : 0;
    return moving;
}

// A draw that stood last frame where it stands, at half its size about its own origin: last frame a point of it was
// at d + 0.5 l, where l is the point in the model (posed) and d the draw's position; now it is at d + l. So it moved
// 0.5 l units, 4 l pixels -- and l is the pixel's own place less d. Its motion, worked by hand at any pixel it covers,
// is 4 x (the pixel's centre - d).
BRITE::ModelDrawCommand ShrunkLastFrame(BRITE::ModelDrawCommand draw) {
    draw.Previous = BRITE::Placement{draw.Position, draw.Rotation, {0.5f, 0.5f, 1.0f}};
    return draw;
}

} // namespace

// A posed draw's motion is skinned on the GPU, at both ends of the motion, as the CPU skinner's is.
//
// BY HAND: the arm at the origin, "slide" at 1 s (its tip moved (1, 0): v2 (1, 1), v3 (0, 1), v4 (1.5, 2), v5 (0.5,
// 2)), shrunk to half last frame (ShrunkLastFrame), so its motion is 4 x the pixel's centre.
//   The pixel under (1, 1.75): column floor(4.75 x 8) = 38, centre x 38.5 / 8 - 3.75 = 1.0625; row floor(3.25 x 8) =
//   26, centre y 5 - 26.5 / 8 = 1.6875. The slid upper quad at y 1.6875 runs from 0 + 0.5 x 0.6875 = 0.34375 to
//   1.34375, so it covers the centre, and the arm at rest (x up to 0.5) does not: motion (4.25, 6.75).
//   The pixel under (0, 0.25): centre (0.0625, 0.1875), in the lower quad (x -0.41 to 0.59 there): motion (0.25, 0.75).
//   The pixel under (-0.3, 1.9): centre (-0.3125, 1.9375), covered at rest but not slid (the slid quad starts at
//   0.46875 there): nothing moving is drawn there, motion 0.
// A velocity draw skinned at one end only -- last frame's point from the bound vertex -- would put last frame's point
// at 0.5 (l - (w, 0)), w the tip's weight there (0.5 + 0.5 x 0.6875 = 0.84375 at y 1.6875), and read 4.25 + 4 x 0.84375
// = 7.625 at the first pixel.
//
// AGAINST THE CPU SKINNER: the same draw in three poses (moved and turned, a blend, one clip), placed at (0.03, 0.02)
// so no edge of it passes through a pixel's centre, which moved last frame by a turn of 10 degrees about z, a scale of
// 0.9 and a step of (-0.25, 0.1) -- so its motion differs from point to point of the posed surface -- on this backend
// and on one that refuses every skinned shader (which skins the lit and the velocity draws on the CPU, as before).
// TOLERANCE: 0.01 of a pixel in x and in y at every pixel. The two skin the same vertices by the same matrices; they
// differ by the rounding of two float evaluations, a few millionths of a unit -- 8 pixels a unit, so some 1e-5 of a
// pixel -- and neither covers a pixel centre the other does not (no edge passes within that of a centre).
//
// Mutations: the velocity draw of a posed mesh through the plain program (its bound geometry) -> nothing moving at the
// slid tip, 0 for (4.25, 6.75); the bones not sent to the velocity shader -> the arm collapsed to a point, 0 again;
// last frame's point from the bound vertex -> 7.625; the velocity draw skinned on the CPU within the cap -> one CPU
// skinning, not none.
TEST_F(SkeletalAnimationTest, APosedDrawsMotionIsSkinnedOnTheGpuAsTheCpuSkinsIt) {
    const BRITE::ModelHandle model = Arm();
    const std::vector<float> slid =
        BlurredMotion(m_backend, {ShrunkLastFrame(Draw(model, 0.0f, BRITE::ModelPose::FromClip(SLIDE, 1.0f)))});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedDraws(), 1) << "the lit draw, on the GPU";
    EXPECT_EQ(m_backend.LastPassGpuSkinnedVelocityDraws(), 1) << "the velocity draw, on the GPU";
    EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 0) << "no pass skinned it on the CPU";
    ExpectMotion(slid, 1.0f, 1.75f, 4.25f, 6.75f, "the slid tip");
    ExpectMotion(slid, 0.0f, 0.25f, 0.25f, 0.75f, "the lower quad");
    ExpectMotion(slid, -0.3f, 1.9f, 0.0f, 0.0f, "where the tip was at rest");

    RaylibRenderBackend cpu;
    cpu.RefuseGpuSkinningForTest();
    const BRITE::ModelHandle onCpu =
        cpu.LoadModel(WriteSkinnedGltf(m_folder, "arm_cpu", ArmJoints(), ArmClips()).c_str());
    ASSERT_NE(onCpu, BRITE::NullModelHandle);
    const float sin5 = 0.0871557f, cos5 = 0.9961947f; // a turn of 10 degrees about z: (0, 0, sin 5, cos 5)
    const std::vector<std::pair<const char*, BRITE::ModelPose>> poses = {
        {"moved and turned", MovedAndTurned()},
        {"a blend", BRITE::ModelPose::FromBlend({SLIDE, 0.5f}, {LIFT, 0.25f}, 0.25f)},
        {"one clip", BRITE::ModelPose::FromClip(SLIDE, 1.0f)},
    };
    for (const auto& [name, pose] : poses) {
        BRITE::ModelDrawCommand gpuDraw = Draw(model, 0.03f, pose);
        gpuDraw.Position.y = 0.02f;
        gpuDraw.Previous = BRITE::Placement{{-0.22f, 0.12f, 0.0f}, {0.0f, 0.0f, sin5, cos5}, {0.9f, 0.9f, 1.0f}};
        BRITE::ModelDrawCommand cpuDraw = gpuDraw;
        cpuDraw.Model = onCpu;
        const std::vector<float> gpuMotion = BlurredMotion(m_backend, {gpuDraw});
        EXPECT_EQ(m_backend.LastPassGpuSkinnedVelocityDraws(), 1) << name;
        EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 0) << name;
        const std::vector<float> cpuMotion = BlurredMotion(cpu, {cpuDraw});
        EXPECT_EQ(cpu.LastPassGpuSkinnedVelocityDraws(), 0) << name << ": the refusing device skins on the CPU";
        EXPECT_EQ(cpu.LastPassCpuSkinnings(), 1) << name << ": once, for the lit and the velocity draws";
        // The arm's two unit squares cover 2 x 64 = 128 pixels, less what a pose folds over.
        EXPECT_GT(Moving(cpuMotion), 60) << name << ": the CPU skinner's arm moves";
        float largest = 0.0f;
        for (std::size_t i = 0; i < gpuMotion.size(); i += 4)
            largest = std::max(
                {largest, std::fabs(gpuMotion[i] - cpuMotion[i]), std::fabs(gpuMotion[i + 1] - cpuMotion[i + 1])});
        EXPECT_LE(largest, 0.01f) << name;
    }

    // An opted-out posed draw (MotionBlurred off) is marked exempt where its pose puts it, skinned on the GPU too: the
    // slid tip at (1, 1.75) is marked, and the pixel the tip covers at rest, (-0.3, 1.9), is not. (Something must move
    // for the pass to blur: a slid arm far to the left, at x -2.5, whose pixels do not reach x -0.75.)
    BRITE::ModelDrawCommand exempt = Draw(model, 0.0f, BRITE::ModelPose::FromClip(SLIDE, 1.0f));
    exempt.MotionBlurred = false;
    const std::vector<float> marked =
        BlurredMotion(m_backend, {ShrunkLastFrame(Draw(model, -2.5f, BRITE::ModelPose::FromClip(LIFT, 0.0f))), exempt});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedVelocityDraws(), 2) << "the moving arm and the exempt one, a mesh each";
    EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 0);
    EXPECT_EQ(marked[MotionIndex(1.0f, 1.75f) + 2], 1.0f) << "the exempt arm's slid tip is marked";
    EXPECT_EQ(marked[MotionIndex(-0.3f, 1.9f) + 2], 0.0f) << "where its tip is at rest is not";
    cpu.UnloadModel(onCpu);
}

// A draw's pose stays with its own velocity draw: the next draw of the same model, in the same pass or the next, is
// skinned by its own pose alone. Each draw shrunk to half last frame about its own position d: motion 4 x (centre - d).
//
//   Same pass: "slide" at 1 s at d = (-1.5, 0) -- the pixel under (-0.5, 1.75), centre (-0.4375, 1.6875), is its slid
//   tip, local (1.0625, 1.6875) as in the case above: (4.25, 6.75) -- then the turned tip (MovedAndTurned with root at
//   rest) at d = (1.5, 0). Turned, the tip's quad is v3 (-0.25, 0.75), v2 (0.25, 1.25), v4 (-1, 1.5), v5 (-1, 0.5)
//   (tip takes v to R(v - (0, 1)) + (0, 1), R a quarter turn, v2 and v3 half way to root's), at d: (1.25, 0.75),
//   (1.75, 1.25), (0.5, 1.5), (0.5, 0.5). The pixel under (0.75, 1): column 36, centre x 36.5 / 8 - 3.75 = 0.8125; row
//   32, centre y 5 - 32.5 / 8 = 0.9375; in the triangle (1.25, 0.75) (0.5, 1.5) (0.5, 0.5), which at y 0.9375 runs
//   from 0.5 to 1.25 - 0.1875 = 1.0625. Its motion: 4 x (0.8125 - 1.5, 0.9375) = (-2.75, 3.75).
//   Next pass: the turned tip at d = (1.5, 0) alone, after a pass that drew the slide there: (-2.75, 3.75) again.
//
// Mutation: the velocity draw's bones sent once and kept for every later draw (the pose kept) -> the turned draw's
// motion drawn in the slide's pose, which does not reach (0.8125, 0.9375) (the slid lower quad starts at x 1.47 there):
// 0, in the same pass and the next.
TEST_F(SkeletalAnimationTest, APosesMotionDoesNotLeakIntoTheNextVelocityDraw) {
    const BRITE::ModelHandle model = Arm();
    BRITE::ModelPose turned = MovedAndTurned();
    turned.Bones[0].Translation = {0.0f, 0.5f, 0.0f};

    const std::vector<float> samePass =
        BlurredMotion(m_backend, {ShrunkLastFrame(Draw(model, -1.5f, BRITE::ModelPose::FromClip(SLIDE, 1.0f))),
                                  ShrunkLastFrame(Draw(model, 1.5f, turned))});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedVelocityDraws(), 2);
    ExpectMotion(samePass, -0.5f, 1.75f, 4.25f, 6.75f, "the slide's tip");
    ExpectMotion(samePass, 0.75f, 1.0f, -2.75f, 3.75f, "the turned tip, in the same pass");

    BlurredMotion(m_backend, {ShrunkLastFrame(Draw(model, 1.5f, BRITE::ModelPose::FromClip(SLIDE, 1.0f)))});
    const std::vector<float> nextPass = BlurredMotion(m_backend, {ShrunkLastFrame(Draw(model, 1.5f, turned))});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedVelocityDraws(), 1);
    EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 0);
    ExpectMotion(nextPass, 0.75f, 1.0f, -2.75f, 3.75f, "the turned tip, in the next pass");
}

// A model with no skin has its motion drawn exactly as before: by the same plain velocity program, whatever posed draws
// come before it. A square (x -0.5 to 0.5, y 0 to 1 in the model) at x 2.5 that stood at x 2 last frame moved 0.5, +4
// pixels: alone, and after a posed arm at x -2 ("lift" at 0.5 s, moving too) in the same pass, its side of the motion
// (x from 0.75, columns 36 to 63) is the same float for float, and its middle, the pixel under (2.5, 0.5), reads (4,
// 0).
//
// Mutation: the plain velocity program not put back after a skinned draw -> the square drawn by the skinned one, its
// vertices sent to bone 1 by the attribute default (0, 0, 0, 1), which the lift moved up 0.5: the square's motion is
// drawn half a unit higher, its side differs.
TEST_F(SkeletalAnimationTest, AModelWithNoSkinHasItsMotionDrawnAsBeforeAfterASkinnedOne) {
    const BRITE::ModelHandle arm = Arm();
    BRITE::MeshData square;
    square.Positions = {{-0.5f, 0.0f, 0.0f}, {0.5f, 0.0f, 0.0f}, {0.5f, 1.0f, 0.0f}, {-0.5f, 1.0f, 0.0f}};
    square.Normals.assign(4, {0.0f, 0.0f, 1.0f});
    square.Indices = {0, 1, 2, 0, 2, 3};
    const BRITE::ModelHandle plain = m_backend.LoadModelFromMesh(square);
    ASSERT_NE(plain, BRITE::NullModelHandle);
    m_models.push_back(plain);

    BRITE::ModelDrawCommand squareDraw = Draw(plain, 2.5f);
    squareDraw.Previous = BRITE::Placement{{2.0f, 0.0f, 0.0f}, squareDraw.Rotation, squareDraw.Scale};
    const BRITE::ModelDrawCommand armDraw = ShrunkLastFrame(Draw(arm, -2.0f, BRITE::ModelPose::FromClip(LIFT, 0.5f)));
    const std::vector<float> alone = BlurredMotion(m_backend, {squareDraw});
    const std::vector<float> after = BlurredMotion(m_backend, {armDraw, squareDraw});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedVelocityDraws(), 1);
    ExpectMotion(alone, 2.5f, 0.5f, 4.0f, 0.0f, "the square");
    int differing = 0;
    for (int row = 0; row < SIZE; ++row)
        for (int column = 36; column < SIZE; ++column)
            for (std::size_t c = 0; c < 4; ++c) {
                const std::size_t i = static_cast<std::size_t>(row * SIZE + column) * 4 + c;
                differing += alone[i] != after[i];
            }
    EXPECT_EQ(differing, 0) << "floats of the square's motion a skinned draw before it changed";
}

// THE BONE CAP in the velocity draw, as in the lit draw (AModelOverTheBoneCapIsSkinnedOnTheCpu): the velocity shader's
// array is boneRows[0] to boneRows[191] -- 200 of the 256 vertex uniform vectors with its two matrices -- so a model of
// 64 bones has its motion skinned on the GPU, one of 65 on the CPU, and both move alike. Each slid ("slide" at 1 s, tip
// moved (1, 0)) and shrunk to half last frame at the origin: the slid tip's pixel, centre (1.0625, 1.6875), reads
// (4.25, 6.75) (the first case).
//
// Mutation: the cap not checked in the velocity draw (every skin's motion on the GPU) -> the 65-bone model's bones go
// to a program whose array has no bone 64, and its meshes have no bone buffers: drawn at rest, nothing moving at the
// slid tip.
TEST_F(SkeletalAnimationTest, AModelOverTheBoneCapHasItsMotionSkinnedOnTheCpu) {
    EXPECT_TRUE(m_backend.SkinnedVelocityVariantHasUniform("boneRows[191]")) << "the last row of bone 63";
    EXPECT_FALSE(m_backend.SkinnedVelocityVariantHasUniform("boneRows[192]")) << "there is no bone 64";

    auto load = [&](const char* name, int fillers) {
        const BRITE::ModelHandle model =
            m_backend.LoadModel(WriteSkinnedGltf(m_folder, name, ArmBelow(fillers), SlideOfTip(fillers + 1),
                                                 static_cast<unsigned char>(fillers))
                                    .c_str());
        EXPECT_NE(model, BRITE::NullModelHandle);
        m_models.push_back(model);
        return model;
    };
    const BRITE::ModelHandle atCap = load("cap64", 62);
    const BRITE::ModelHandle overCap = load("cap65", 63);

    const std::vector<float> gpu =
        BlurredMotion(m_backend, {ShrunkLastFrame(Draw(atCap, 0.0f, BRITE::ModelPose::FromClip(0, 1.0f)))});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedVelocityDraws(), 1) << "64 bones: on the GPU";
    EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 0);
    ExpectMotion(gpu, 1.0f, 1.75f, 4.25f, 6.75f, "64 bones: the slid tip");

    const std::vector<float> cpu =
        BlurredMotion(m_backend, {ShrunkLastFrame(Draw(overCap, 0.0f, BRITE::ModelPose::FromClip(0, 1.0f)))});
    EXPECT_EQ(m_backend.LastPassGpuSkinnedVelocityDraws(), 0) << "65 bones: not on the GPU";
    EXPECT_EQ(m_backend.LastPassCpuSkinnings(), 1) << "65 bones: on the CPU, once for the lit and the velocity draws";
    ExpectMotion(cpu, 1.0f, 1.75f, 4.25f, 6.75f, "65 bones: the slid tip");
}

// A device that refuses the velocity shader's skinned variant alone has a posed draw's motion skinned on the CPU, and
// nothing else: its lit draw is still skinned on the GPU, the model still skins on the GPU, and the motion is the same
// (the slid tip's (4.25, 6.75), the first case).
//
// Mutation: the refusal taken as a refusal of every skinned shader (GPU skinning off for good) -> the lit draw skinned
// on the CPU, and the model no longer skins on the GPU.
TEST_F(SkeletalAnimationTest, ARefusedVelocityShaderCostsTheVelocityDrawAlone) {
    RaylibRenderBackend refusing;
    refusing.RefuseSkinnedVelocityForTest();
    const BRITE::ModelHandle model =
        refusing.LoadModel(WriteSkinnedGltf(m_folder, "arm_refusing", ArmJoints(), ArmClips()).c_str());
    ASSERT_NE(model, BRITE::NullModelHandle);
    for (int pass = 0; pass < 2; ++pass) {
        const std::vector<float> slid =
            BlurredMotion(refusing, {ShrunkLastFrame(Draw(model, 0.0f, BRITE::ModelPose::FromClip(SLIDE, 1.0f)))});
        EXPECT_EQ(refusing.LastPassGpuSkinnedDraws(), 1) << pass << ": the lit draw, still on the GPU";
        EXPECT_EQ(refusing.LastPassGpuSkinnedVelocityDraws(), 0) << pass;
        EXPECT_EQ(refusing.LastPassCpuSkinnings(), 1) << pass << ": the velocity draw, on the CPU";
        ExpectMotion(slid, 1.0f, 1.75f, 4.25f, 6.75f, "the slid tip");
    }
    EXPECT_TRUE(refusing.ModelSkinsOnGpu(model));
    EXPECT_FALSE(refusing.SkinnedVelocityVariantHasUniform("boneRows[0]")) << "refused";
    refusing.UnloadModel(model);
}
