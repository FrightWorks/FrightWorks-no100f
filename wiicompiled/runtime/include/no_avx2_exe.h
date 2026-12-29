#pragma once

// The game's second program in a release: the same game built for processors without AVX2 (RECOMP_X86_64_LEVEL 2), beside
// the normal one and named after it with this suffix: FrightWorks-No100F-Game-NoAVX2(.exe). The normal one starts it by
// itself on such a processor (host_cpu_baseline.cpp), so launchers and shortcuts only ever know the normal name.
// tools/build-no100f.ps1 and build-no100f-linux.sh give it this name.
// Macros only: host_cpu_baseline.cpp must not pull in anything else.
#define RECOMP_NO_AVX2_SUFFIX "-NoAVX2"
#define RECOMP_NO_AVX2_SUFFIX_W L"-NoAVX2"
