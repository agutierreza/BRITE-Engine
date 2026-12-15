# BRITE Engine

**BRITE** is a C++20 game-engine framework, built as a set of static libraries. Its core is an ECS orchestrator: an
[EnTT](https://github.com/skypjack/entt) registry as the one source of truth, a fixed-timestep loop, a stack of scenes,
and a data-driven render pass. Everything that touches an operating system or a third-party library -- the window, the
input, the drawing, the physics solver, the audio, the saved game -- sits behind an interface in an optional **module**,
so a project builds only what it uses. Today's modules are a raylib backend (window, input, rendering, glTF models and
PBR lighting), Box2D and Box3D physics, SoLoud audio, PhysicsFS persistence, a content/manifest layer and a debug-UI
binding.

The name is the stack it started on: **B**ox2D/Box3D, **R**aylib, **I**mGui and **I**nput, **T**racy and **T**weeny,
**E**nTT. It is an experimental engine, written to learn engine architecture by building it, and it is early: expect
interfaces to change.

This README says only what has been run. A statement that has not been tried says **unverified**.

---

## Install (Windows)

What a build was last verified on: **Windows 11, MSYS2 `clang64`** -- clang 22.1.8, CMake 4.4.0, Ninja 1.13.2 -- from a
cold clone, with nothing else installed (no vcpkg, no Visual Studio, no Python).

1. Install [MSYS2](https://www.msys2.org/) and open its **CLANG64** shell (not MSYS, not MINGW64).
2. In it, install the toolchain:

```bash
pacman -S mingw-w64-clang-x86_64-clang mingw-w64-clang-x86_64-cmake mingw-w64-clang-x86_64-ninja
```

3. **Network access to github.com at configure time.** CMake downloads the dependencies as archives from GitHub (11 of
   them for BRITE's own default build, GoogleTest included; 12 with the profiler on; fewer with modules off -- see
   below). `git` is not needed to build, only to clone.
4. **A graphics driver with OpenGL 3.3** to open a window. Some of BRITE's tests open one too.

**Unverified:** GCC, MSVC and Visual Studio generators; Linux and macOS (the CMake links Windows system libraries under
`if(WIN32)` and nothing else, so a port may be small, but nobody has tried); CMake older than 4.4 (the file asks for
3.20).

## Build and test BRITE

```bash
git clone https://github.com/agutierreza/BRITE-Engine.git
cd BRITE-Engine
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

* **State the build type.** Left empty, nothing is optimised. **Debug turns on AddressSanitizer and UBSan** for the
  engine and everything linked to it (`BRITE_ENABLE_SANITIZERS`, on by default only for Debug): slower, but a memory error
  is named where it happens. Release switches them off.
* On the verified machine a cold configure took about 45 s (it downloads every dependency), the build about 50 s, and
  BRITE's own suite, then about 200 cases, under a minute. The suite lists 485 cases today; that run has not been timed
  again.
* `ctest` runs **BRITETests**, which is built only when BRITE is the top-level project. **Several tests open a window**
  (a hidden one, but it needs the OpenGL driver). Build every target before running ctest: one test reads a manifest the
  build writes.
* The same build compiles `examples/hello` (below) into `build/examples/hello/hello.exe`, and `examples/lit_cube` -- a
  cube drawn by the lit (PBR) path, from geometry made in code, under a sun and an ambient light -- into
  `build/examples/lit_cube/lit_cube.exe`.

## Use BRITE from your own project

BRITE is consumed as a subdirectory: put the folder beside or inside your project (a clone, a git submodule) and
`add_subdirectory` it. There is no `install()` or `find_package`. `examples/hello` is a complete project of exactly
this shape and is built with every engine build, so what follows cannot drift from code that compiles.

`examples/hello/CMakeLists.txt`:

```cmake
# hello: a BRITE application, and the pattern for your own.
#
# This file is two things at once. Built from BRITE's own tree (cmake -S . -B build, the default when BRITE is the
# top-level project) it just adds the `hello` target. Used as a project of its own -- copy this folder anywhere, set
# BRITE_DIR to where BRITE-Engine is -- it adds BRITE as a subdirectory first, which is how your project uses BRITE.
cmake_minimum_required(VERSION 3.20)
project(Hello CXX)

if(NOT TARGET BRITE::Raylib)
    # Where BRITE-Engine is: a clone beside your project, a git submodule, wherever. The default is this tree.
    set(BRITE_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." CACHE PATH "The BRITE-Engine folder")

    # BRITE builds everything by default and downloads what it builds. A window needs only the raylib module:
    # switch off the rest, which also skips their downloads.
    set(BRITE_BUILD_BOX2D OFF)
    set(BRITE_BUILD_BOX3D OFF)
    set(BRITE_BUILD_AUDIO OFF)
    set(BRITE_BUILD_PERSISTENCE OFF)
    set(BRITE_BUILD_CONTENT OFF)
    set(BRITE_BUILD_DEBUG_UI OFF)
    set(BRITE_BUILD_UI OFF)

    add_subdirectory("${BRITE_DIR}" brite)
endif()

add_executable(hello main.cpp)
target_link_libraries(hello PRIVATE BRITE::Raylib)
```

To start your own project: copy `examples/hello` out of the BRITE folder and give it BRITE's location,

```bash
cmake -S hello -B hello/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBRITE_DIR=C:/path/to/BRITE-Engine
cmake --build hello/build
hello/build/hello.exe
```

(That is the command line this README's author ran from an empty folder. A configure downloads the dependencies into
your project's build folder again; set `FETCHCONTENT_BASE_DIR` to share one download between projects.)

The things to know:

* **Link `BRITE::Raylib`** for a window; it brings the core (`BRITE::Core`) with it. `BRITEEngine` links the core and
  every module you left on. Each module has a target of the same shape (`BRITE::Box2D`, `BRITE::Audio`, ...).
* **Turn off the modules you do not use**, as above: each `BRITE_BUILD_*` option that is off is a library not built and
  archives not downloaded. They default to ON.
* Set the options **before** `add_subdirectory`.
* When you add BRITE this way it builds neither its own tests nor its examples.

`examples/hello/main.cpp`, the application:

```cpp
// hello: the smallest BRITE application that draws something that moves.
//
// A window, one scene, one entity with a 3D cube, and a camera. Everything here is the engine's real API: the README
// quotes this file, and it is built with every engine build, so it cannot go stale.
//
//   hello            runs until the window is closed
//   hello --frames N runs N fixed ticks (60 a second) and exits, for a script to start it and see it end

#include <Backends/Raylib/RaylibApplicationBackend.hpp>
#include <Backends/Raylib/RaylibInputBackend.hpp>
#include <Backends/Raylib/RaylibRenderBackend.hpp>
#include <ECS/Components.hpp>
#include <Framework/Application.hpp>
#include <Framework/Scene.hpp>
#include <Systems/RenderSystem.hpp>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>

using namespace brite::framework;

class HelloScene : public Scene {
  public:
    HelloScene(Application* app, int ticksToRun) : Scene(app), m_ticksToRun(ticksToRun) {}

    // Spawn the entities and aim the camera. Called once, when the scene is pushed.
    void OnStart() override {
        m_cube = m_registry.create();
        m_registry.emplace<BRITE::TransformComponent>(m_cube);
        auto& cube = m_registry.emplace<BRITE::Primitive3DComponent>(m_cube);
        cube.Type = BRITE::Primitive3DType::Cube;
        cube.Size = {2.0f, 2.0f, 2.0f};
        cube.Tint = BRITE::Color{230, 90, 40, 255};

        m_camera.position = {6.0f, 5.0f, 6.0f};
        m_camera.target = {0.0f, 0.0f, 0.0f};
        m_camera.up = {0.0f, 1.0f, 0.0f};
        m_camera.fovy = 45.0f;
        m_camera.projection = BRITE::CameraProjection::Perspective;
    }

    // Game logic, 60 times a second whatever the frame rate. `dt` is the fixed step, 1/60 s.
    void OnLogicStep(double dt) override {
        m_seconds += dt;
        auto& transform = m_registry.get<BRITE::TransformComponent>(m_cube);
        const float halfTurn = static_cast<float>(m_seconds) * 0.5f;
        transform.Rotation = {0.0f, std::sin(halfTurn), 0.0f, std::cos(halfTurn)}; // a quaternion: spin about +y
        transform.Position.x = 2.0f * std::sin(static_cast<float>(m_seconds));

        if (m_ticksToRun > 0 && ++m_ticksRun >= m_ticksToRun)
            m_app->Quit();
    }

    // Describe what to draw. RenderSystem turns every entity with a TransformComponent and a
    // Primitive3DComponent (or a SpriteComponent) into draw commands in `pass`; the backend draws the pass.
    void OnRender(BRITE::RenderPass& pass) override {
        BRITE::RenderSystem::Update(m_registry, pass, nullptr, &m_camera);
    }

  private:
    entt::entity m_cube{entt::null};
    BRITE::Camera3D m_camera{};
    double m_seconds = 0.0;
    int m_ticksToRun;
    int m_ticksRun = 0;
};

class HelloApp : public Application {
  public:
    HelloApp(int ticksToRun)
        : Application(std::make_unique<BRITE::Backends::Raylib::RaylibApplicationBackend>(),
                      std::make_unique<BRITE::Backends::Raylib::RaylibInputBackend>(),
                      std::make_unique<BRITE::Backends::Raylib::RaylibRenderBackend>(), "Hello BRITE", "hello", "hello",
                      800, 600),
          m_ticksToRun(ticksToRun) {}

  protected:
    void OnStart() override {
        PushScene(std::make_shared<HelloScene>(this, m_ticksToRun));
    }

  private:
    int m_ticksToRun;
};

int main(int argc, char** argv) {
    int ticksToRun = 0; // 0: until the window is closed
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::strcmp(argv[i], "--frames") == 0)
            ticksToRun = std::atoi(argv[i + 1]);
    }
    HelloApp app(ticksToRun);
    app.Run();
    return 0;
}
```

The three pieces to construct are the backends -- `RaylibApplicationBackend` (window and clock), `RaylibInputBackend`,
`RaylibRenderBackend` -- passed to `Application`. Swapping a backend means passing a different class that implements
`IApplicationBackend`, `IInputBackend` or `IRenderBackend`.

## The modules and their options

All are ON by default. A module's dependencies are fetched only when it is on.

| Option | Library target | What it is | What it fetches |
|---|---|---|---|
| *(always)* | `BRITE::Core` | the application, scenes, input layer, ECS components, render pass, the interfaces | EnTT v3.13.1, spdlog v1.17.0 |
| `BRITE_BUILD_RAYLIB` | `BRITE::Raylib` | window, input, rendering, glTF models, PBR shader | raylib (one pinned commit of its `master`), nlohmann_json v3.11.3 |
| `BRITE_BUILD_BOX2D` | `BRITE::Box2D` | the 2D physics backend and the area-of-interest system | Box2D v3.0.0 |
| `BRITE_BUILD_BOX3D` | `BRITE::Box3D` | the 3D physics backend | Box3D (the `main` archive) |
| `BRITE_BUILD_AUDIO` | `BRITE::Audio` | the sounds a scene keeps | SoLoud RELEASE_20200207 |
| `BRITE_BUILD_PERSISTENCE` | `BRITE::Persistence` | packed assets and a saved game state | PhysicsFS (one pinned commit), nlohmann_json |
| `BRITE_BUILD_CONTENT` | `BRITE::Content` | shipped files read through one root, and a manifest | nlohmann_json |
| `BRITE_BUILD_UI` | `BRITE::UI` | RmlUi documents and stylesheets, drawn through the render pass; default ON only when raylib is on | RmlUi 6.3 (pinned by hash), PhysicsFS |
| `BRITE_BUILD_DEBUG_UI` | `BRITE::DebugUI` | rlImGui on the include path (nothing calls it yet; needs raylib) | rlImGui (the `main` archive) |
| `BRITE_ENABLE_PROFILER` | *(in the core)* | the Tracy profiler (below); **OFF by default** | Tracy v0.10, when on |
| `BRITE_ENABLE_SANITIZERS` | | ASan and UBSan; default ON for Debug builds only | |
| `BRITE_BUILD_TESTS` | `BRITETests` | BRITE's own suite; default ON only at the top level, and not on the web | GoogleTest v1.14.0 |
| `BRITE_BUILD_EXAMPLES` | `hello`, `lit_cube`, `ui_menu` | `examples/hello` and `examples/lit_cube`, and `examples/ui_menu` when the UI module is built; default ON only at the top level; needs raylib | |

Box3D and rlImGui are fetched from a moving branch, and not pinned: a clean configure next month can build different
code than a build today. raylib is pinned to one commit of its `master` branch, and moves only when that pin is changed.

## The frame

**What a scene implements.** `Scene` (`include/Framework/Scene.hpp`) declares six hooks, each empty by default, and two
switches that are true by default:

```cpp
virtual void OnStart() {}
virtual void OnInstantiation() {}
virtual void OnLogicStep(double dt) {}
virtual void OnRenderPrepStep(double dt) {}
virtual void OnRender(BRITE::RenderPass& pass) {}
virtual void OnShutdown() {}

virtual bool BlocksUpdate() const { return true; } // true: no scene under this one ticks
virtual bool BlocksRender() const { return true; } // true: no scene under this one is drawn
```

The hooks are what a scene overrides; the frame below says when they run. A fixed tick has five phases, and only three
of them are hooks: the other two are calls the `Application` makes on the scene's `PhysicsSystem`, which a scene does
not override.

**The clock.** The fixed step is 1/60 s -- 60 ticks a second -- until `SetFixedTimeStep` changes it, and every tick hook
is passed that step as `dt`. Rendering is not tied to it: the constructor asks the application backend, when there is
one, for a target of 144 frames a second (`SetTargetFPS` changes it; the raylib backend ignores it on the web, where the
browser paces the frames). Each frame measures its own length on the backend's clock (`IApplicationBackend::GetTime`),
counts at most 0.25 s of it, multiplies it by the time scale (`SetTimeScale`, 1 by default) and adds it to an
accumulator; each whole step in the accumulator is one tick. So a frame runs no tick, one, or several. With no
application backend the clock reads 0 and no tick runs.

**Starting and stopping.** `Run`, or the first `RunFrame`, calls `Application::OnStart` once, before the first frame:
that is where an application queues its first scene. Before every frame, the first included, the loop stops if `Quit`
has been called or the window asks to close; a frame that has begun runs to its end. Stopping shuts no scene down. The
`Application`'s destructor does: it calls `OnShutdown` on every scene on the stack, top first, and drops any scene
change still queued.

**One frame, in the order `Application::Frame` runs it:**

1. The window changes asked for (`SetWindowMode`, `SetWindowSize`) are applied, then the window and draw sizes are read.
2. The queued scene changes are applied, in the order they were asked for (below). A pushed scene's `OnStart` runs
   here, and so does a removed scene's `OnShutdown`.
3. When the stack is not empty, `InputManager::PollVariable` queues this frame's input events on the top scene's
   `entt::dispatcher` (kept in its registry's context, and made there if it is missing). Then the input backend polls
   its events.
4. The fixed ticks the clock owes. Each tick:
   * when the stack is not empty, `InputManager::FlushFixed` clears the last tick's presses, releases and claims, then
     applies the input events queued on the top scene's dispatcher since the last tick;
   * `Application::OnFixedTick(dt)` runs, once, before any scene, whether the stack is empty or not;
   * the stack is walked from the top down, and each scene runs all five phases before the scene under it starts:
     1. `OnInstantiation()` -- spawn and destroy entities;
     2. `GetPhysicsSystem().PreStep(registry)` -- the physics backend (Box2D's or Box3D's) makes bodies, shapes and
        joints for the components that have none yet (a scene has no physics, and both physics phases do nothing,
        until it is given a backend with `GetPhysicsSystem().Init(registry, backend)`);
     3. `OnLogicStep(dt)` -- gameplay and input;
     4. `GetPhysicsSystem().Step(registry, dt)` -- the solver steps, and the backend copies the result back into the
        `TransformComponent` of each body that is not static;
     5. `OnRenderPrepStep(dt)` -- camera work, interpolation.

     The walk stops after the first scene whose `BlocksUpdate()` is true. By default that is the top scene, so only it
     ticks.
5. `TickFraction()` is set from the time left in the accumulator (below).
6. The scenes to draw are found from the top of the stack down, to and including the first whose `BlocksRender()` is
   true (by default only the top scene). Their `OnRender(pass)` is called from the bottom up, all into one `RenderPass`
   cleared to black.

**Where `OnRender` draws.** With no internal resolution, the pass's target is the window (`TargetFramebuffer` is
`NullTextureHandle`) and the pass is submitted as it is. After `SetInternalResolution(width, height)` the pass's target
is a framebuffer of that size, with `ApplicationOptions::MultisampleCount` samples. Each shader added with
`AddPostProcessShader` then runs over the picture in turn, alternating between that framebuffer and a second one, and
the result is drawn into the window scaled by one factor on both axes and centred (letterboxed). Post-process shaders
run only on this path. With no render backend -- or, with no internal resolution, no application backend -- no
`OnRender` is called.

**Scene changes are deferred to the next frame.** `PushScene`, `PopScene` and `ChangeScene` only queue a `SceneAction`.
The queue is applied at step 2 of the next frame (for changes asked for in `Application::OnStart`, the first frame), so
the stack never changes under a tick or a render, and a scene may ask for a change from `OnInstantiation`,
`OnLogicStep`, `OnRenderPrepStep` or `OnRender`, as the application may from `OnFixedTick`:

* `PushScene` puts the new scene on top of the stack and calls its `OnStart`. A null scene is not pushed.
* `PopScene` calls the top scene's `OnShutdown` and removes it. On an empty stack it does nothing.
* `ChangeScene` replaces the whole stack, not only the top: it calls `OnShutdown` on every scene, top first, clears the
  stack, then pushes the new scene and calls its `OnStart`. With a null scene the stack is left empty.

A `PopScene` and a `PushScene` queued in one frame are applied together, so they replace only the top scene, and no tick
sees the stack without it. The queue is a `std::vector` that step 2 walks as it applies it, so a scene must not ask for
a change from the `OnStart` or `OnShutdown` that step 2 calls: adding to the vector while it is walked is undefined
behaviour.

**What gets drawn.** `OnRender` fills a `RenderPass` (`include/Backends/RenderPass.hpp`), and the render backend draws
that and nothing else. `RenderSystem::Update(registry, pass, camera2d, camera3d)` fills it from the registry: an entity
with a `TransformComponent` and a `SpriteComponent` is a textured 2D sprite, and one with a `TransformComponent` and a
`Primitive3DComponent` is a 3D primitive (cube, sphere, wires, grid) -- which needs the `Camera3D` you pass. **A
physics collider (`RigidBodyComponent`, `BoxColliderComponent`) draws nothing**: an entity with only those is invisible.
Models, lights, lines and rectangles are added to the pass directly (`ModelCommands`, `Lights`, `Line3DCommands`, ...).

**The order a pass is drawn in** is stated on `RenderPass` and does not depend on the order of its lists: the opaque 3D
draws first (models as they are drawn, then the batched primitives and lines; at exactly equal depth the later one wins,
so a line beats a primitive beats a model); then the translucent 3D draws -- a tint or a material with alpha, a glTF
`BLEND` material -- depth-tested and writing no depth, in two groups: *layers* (a model draw with `DepthWrite` off, in the
order submitted), then the rest, farthest first; then the 2D draws. Order-independent transparency is not done: one sort
key per draw (per mesh, for a model; a skinned mesh is sorted by its box at rest, whatever its pose).

**Skinned models.** A model loaded from a glTF or GLB file with a skin keeps its bones, and the clips in its file load
with it (`AddModelClips` adds those of another file made for the same skeleton). `ReadModelSkeleton` lists the bones --
each with its parent and its rest transform -- and the clips, with their names and lengths; `FindBone` and `FindClip`
turn a name into the index a pose uses. A draw poses the model with `ModelDrawCommand::Pose`
(`include/Backends/ModelPose.hpp`): `ModelPose::FromClip(clip, seconds)` for one clip, `FromBlend({a, secondsA},
{b, secondsB}, weight)` for two blended (0 is clip A alone, 1 is clip B), or `FromBones(...)` for a pose from code, one
transform a bone relative to its parent. Times are the caller's, never the wall clock, and are held to the clip's ends;
a draw with no pose draws the model as it was bound, and a model with no skin ignores a pose. A posed draw is skinned in
the lit shader, its shadow in the sun shadows' depth shader in every cascade and its motion in motion blur's velocity
shader -- its bones posed on the CPU, its vertices moved on the GPU -- so it costs bones rather than vertices, and two
draws of one model in one pass each show, cast and streak their own pose. A model with more than `MostGpuSkinBones` (64)
bones, and every posed draw on a device that refuses the skinned shaders, is skinned on the CPU instead, vertices times
posed draws a pass. `ReadPosedModelMeshes` reads the posed geometry back.

**`TickFraction()`.** A frame that falls between two ticks draws the same state as the last, so what moves at one tick a
step moves in steps. `Application::TickFraction()` is how far the clock has advanced into the next tick, in `[0, 1)`,
valid during `OnRender`; keep the previous tick's state and draw `previous + (current - previous) * TickFraction()` to
move on every frame. `hello` does not use it: its cube moves at the tick rate.

## The profiler, and the firewall prompt

**The Tracy profiler is off by default** (`BRITE_ENABLE_PROFILER`). When it is on the `Application` starts it, and **it
listens on the network**: on Windows the first run of any program built with it raises a firewall prompt ("allow public
and private networks"), and every program built from a clone of BRITE gets its own. To profile, put
`set(BRITE_ENABLE_PROFILER ON)` in your `CMakeLists.txt` before `add_subdirectory`, or configure with
`-DBRITE_ENABLE_PROFILER=ON`. Tracy v0.10 is then downloaded and linked into the core, and a Tracy viewer can connect
to the running program. BRITE's `ProfilerLifetimeTests` are built only with it on, so a test build that should check
the profiler's lifetime configures with `-DBRITE_ENABLE_PROFILER=ON`.

## Licence

BRITE Engine is released under the MIT License; see [`LICENSE`](LICENSE). The libraries it fetches or vendors
(`external/tweeny` among them) keep their own licences.
