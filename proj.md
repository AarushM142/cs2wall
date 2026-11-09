# Project: External ESP Architecture – CS2-Inspired Research Prototype

Act as a senior C++ systems programmer and graphics engineer.

I want to develop an external ESP-style overlay for cs2

## 1. Architecture

Build a modular external application with these components:

- **Data Provider:** Supplies simulated player/entity information from a controlled test process.
- **Entity Manager:** Maintains entity information, positions, health, teams and states.
- **World-to-Screen:** Converts 3D world coordinates into 2D screen coordinates using a view-projection matrix.
- **Entity Filtering:** Filters invalid, inactive and friendly entities.
- **Overlay Renderer:** Draws ESP-style visual elements.
- **Overlay Window:** Transparent, borderless, topmost Windows overlay.

## 2. Technology Stack

- C++20
- Win32 API
- DirectX 11
- Dear ImGui
- GLM for mathematical operations
- CMake for build configuration

## 3. Rendering Features

Implement:

- 2D bounding boxes
- Skeleton visualization using simulated bone coordinates
- Health bars
- Player names
- Distance indicators
- Configurable colors
- ESP visibility toggles
- Performance statistics (FPS and frame time)

## 4. World-to-Screen Mathematics

Implement a reusable transformation module.

It must handle:
- View-projection matrices
- Perspective division
- Screen coordinate mapping
- Behind-camera detection
- Invalid and out-of-screen coordinates
- Matrix validation

Explain the mathematical operations clearly.

## 5. Configuration

Provide:
- Toggleable ESP elements
- Adjustable colors
- Adjustable line thickness
- Configurable overlay refresh rate
- JSON configuration persistence

## 6. Engineering Requirements

- Clean modular architecture.
- Separate headers and implementation files.
- No monolithic source files.
- Proper error handling.
- Efficient rendering loop.
- Avoid unnecessary allocations.
- Thread-safe entity data exchange.
- No unnecessary abstractions.

## 7. Development Workflow

Before coding:

1. Inspect the existing repository.
2. Propose the complete folder structure.
3. Explain the architecture and data flow.
4. Identify dependencies.
5. Create an implementation plan.
6. Wait for approval before implementing.

After approval, implement incrementally and verify that each module compiles.

