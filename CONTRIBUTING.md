# Contributing

Bug reports, fixes and features are all welcome.

This software controls real aircraft. If a change affects what is sent to a vehicle, say so in
the pull request, and test it in a simulator before trying it on hardware.

## Before you start

- **A bug**: open an issue with what you did, what happened, your platform, and the autopilot
  and its version. If you already have the fix, go straight to a pull request
- **A new feature, or a large change**: open an issue first, so we can agree on the approach
  before you spend time on it

## Making a change

1. Fork the repository and branch from `development`
2. Build it: see [Building from Source](README.md#building-from-source)
3. Make the change, in the style of the code around it
4. Run the tests: `ctest --test-dir build --output-on-failure`
5. Open a pull request against `development`

## Pull requests

- Keep to one topic. Two unrelated fixes are two pull requests
- Say what was wrong, what you changed and how you tested it. Add a screenshot if it changes
  how something looks
- Give commits a message that says what they do, such as "Round mission item coordinates on
  upload"
- Update the README or the pages in `site/src/content/docs` if the change makes them wrong

CI builds and tests every pull request on Linux, Windows and macOS. For your first one it
starts only once a maintainer approves the run, so it may sit waiting for a while.

## Code

- C++17. It has to build with GCC, Clang and MSVC
- Drawing belongs in `frontend/`: nothing in `backend/` uses Dear ImGui
- Comments say why, where the code does not make it obvious
- Discuss a new dependency in an issue first. Its licence has to be compatible with Apache 2.0,
  and it needs an entry in `NOTICE`

## Tests

Tests are in `tests/`, one small program each, which returns non-zero on failure. A file named
`<something>_test.cpp` is built and run without being listed anywhere. If it needs source files
as well as headers, add them under **Tests** in `CMakeLists.txt`. A fix for something that can be tested without a vehicle or
a window should come with a test that fails without it.

## Licence

The project is under the [Apache License 2.0](LICENSE), and contributions are accepted under
the same licence. You keep the copyright on what you write. Only submit work you have the right
to contribute.

Start each new C++ file with this header:

```cpp
/**************************************************************************
 * Copyright (C) 2026  The Free Body Problem contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 **************************************************************************/
```
