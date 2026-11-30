#pragma once
// neXt-Ray's version: the release workflow (release.yml) writes the tag's version here before it builds; "dev" in
// every other build. The main menu, the log and crash reports show it; get_modded_exes_version() (the build date,
// which mods compare) stays as it is
#define NEXTRAY_VERSION "dev"
// neXt-Ray RT (the ray tracing fork): its own version, and the neXt-Ray release it is based on
#define NEXTRAY_RT_VERSION "0.3.0"
#define NEXTRAY_RT_BASE "0.2.2"
