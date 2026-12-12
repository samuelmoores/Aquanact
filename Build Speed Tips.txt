Aquanact C++ Build Speed Tips
============================

Parallel builds
---------------
The project uses Ninja, which normally compiles files in parallel by default.
You can set the worker count explicitly:

    cmake --build --preset x64-debug --target AquanactEngine --parallel 8

Adjust the number based on available CPU and memory. More workers can slow the
build if the machine runs short on memory or is already busy.

Reduce unnecessary recompilation
-------------------------------
Changes to widely included headers can cause many C++ files to rebuild. Move
implementation into .cpp files and use forward declarations where practical to
reduce header dependencies and speed up incremental builds.

Precompiled headers
-------------------
A CMake precompiled header can speed up repeated builds when many source files
include the same stable headers. Setting one up causes an initial rebuild, but
can reduce later compile times.

Compiler cache
--------------
A compiler cache such as sccache can reuse results when files are compiled
again, including after clean builds.

Diagnosing slow builds
----------------------
Check CPU, memory, and disk usage during a build. If CPU is already saturated,
adding more workers may not help. If a small source change causes many files to
rebuild, inspect the changed headers and their dependents.
