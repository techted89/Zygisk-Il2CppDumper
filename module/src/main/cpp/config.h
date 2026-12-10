// Runtime target configuration for Zygisk-Il2CppDumper.
//
// The module targets exactly one package at a time. The package is read from a
// config file inside the module directory on every app start, so it can be
// changed with the WebUI (or a root shell) without rebuilding the module.
// An optional dumpPath overrides the default <app_data_dir>/files/dump.cs.
//
// The module directory is obtained through Zygisk's Api::getModuleDir() fd.
// That fd is opened by Zygisk/root and is the supported way to read module
// files from preAppSpecialize(); /data/adb itself is not readable by app
// processes (mode 700 / SELinux), so hardcoding that path here is wrong.

#ifndef ZYGISK_IL2CPPDUMPER_CONFIG_H
#define ZYGISK_IL2CPPDUMPER_CONFIG_H

#include <string>

struct TargetConfig {
    // False when no target should be injected. This is fail-closed: a missing
    // or invalid config never silently falls back to a different package.
    bool enabled = false;

    // Valid Android package name when enabled.
    std::string package;

    // Optional absolute dump file/directory. Empty means the default
    // <app_data_dir>/files/dump.cs. If the path ends in '/' or names an
    // existing directory, the module writes <path>/dump.cs; otherwise it
    // writes exactly that file.
    std::string dump_path;

    // Where the value came from, for logging and the WebUI:
    // "config", "legacy", "default", "config-invalid", "legacy-invalid",
    // "config-error", "none".
    std::string source;

    // Human-readable error/disabled reason, empty when enabled.
    std::string error;
};

// Loads the target config from module_dir_fd (the fd returned by
// zygisk::Api::getModuleDir(), valid during preAppSpecialize).
//
// Resolution order:
//   1. config.json (JSON) in the module directory
//   2. target_package (legacy plain text, one package per file)
//   3. compiled_default from game.h (older builds / no config at all)
//
// A config.json that exists but cannot be parsed or has an invalid package or
// dump path is treated as disabled rather than silently using another target.
TargetConfig load_target_config(int module_dir_fd, const char *compiled_default);

#endif //ZYGISK_IL2CPPDUMPER_CONFIG_H