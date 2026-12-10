// Host unit tests for the runtime config resolver/parser. Build with the
// commands in tests/README.md (the backslash line continuations are not part
// of this comment).

#include "config.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include <fcntl.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {

int failures = 0;
int checks = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        ++checks;                                                            \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                      \
        }                                                                    \
    } while (0)

std::filesystem::path make_temp_dir(const char *prefix) {
    namespace fs = std::filesystem;
    fs::path base = fs::temp_directory_path() / (prefix + std::to_string(::getpid()));
    int suffix = 0;
    while (fs::exists(base)) {
        base = fs::temp_directory_path() / (prefix + std::to_string(::getpid()) + "_" + std::to_string(++suffix));
    }
    fs::create_directories(base);
    return base;
}

void write_file(const fs::path &path, const std::string &content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        std::fprintf(stderr, "FAIL: cannot write %s\n", path.string().c_str());
        std::exit(1);
    }
    out << content;
    out.close();
    if (!out) {
        std::fprintf(stderr, "FAIL: short write %s\n", path.string().c_str());
        std::exit(1);
    }
}

TargetConfig load_dir(const fs::path &dir, const char *default_pkg) {
    int fd = ::open(dir.c_str(), O_RDONLY);
    if (fd < 0) {
        std::perror("open");
        std::exit(1);
    }
    TargetConfig cfg = load_target_config(fd, default_pkg);
    ::close(fd);
    return cfg;
}

void test_default_when_no_config() {
    auto dir = make_temp_dir("il2cpp-cfg-default-");
    auto cfg = load_dir(dir, "com.example.game");
    CHECK(cfg.enabled);
    CHECK(cfg.package == "com.example.game");
    CHECK(cfg.source == "default");
    CHECK(cfg.error.empty());
    CHECK(cfg.dump_path.empty());
}

void test_valid_json_config() {
    auto dir = make_temp_dir("il2cpp-cfg-json-");
    write_file(dir / "config.json",
               "{\"version\":1,\"enabled\":true,\"package\":\"com.example.game\","
               "\"updatedAt\":1700000000,\"updatedBy\":\"webui\"}");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(cfg.enabled);
    CHECK(cfg.package == "com.example.game");
    CHECK(cfg.source == "config");
    CHECK(cfg.error.empty());
}

void test_disabled_config_wins() {
    auto dir = make_temp_dir("il2cpp-cfg-disabled-");
    write_file(dir / "config.json",
               "{\"enabled\":false,\"package\":\"com.example.game\"}");
    write_file(dir / "target_package", "com.legacy.game\n");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(!cfg.enabled);
    CHECK(cfg.package.empty());
    CHECK(cfg.source == "config");
    CHECK(cfg.error.find("disabled") != std::string::npos);
}

void test_missing_package_is_invalid() {
    auto dir = make_temp_dir("il2cpp-cfg-nopkg-");
    write_file(dir / "config.json", "{\"enabled\":true}");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(!cfg.enabled);
    CHECK(cfg.source == "config-invalid");
}

void test_invalid_package_is_invalid() {
    auto dir = make_temp_dir("il2cpp-cfg-badpkg-");
    write_file(dir / "config.json", "{\"package\":\"not a package\"}");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(!cfg.enabled);
    CHECK(cfg.source == "config-invalid");
}

void test_malformed_json_is_invalid() {
    auto dir = make_temp_dir("il2cpp-cfg-malformed-");
    write_file(dir / "config.json", "{\"package\":\"com.example.game\",}");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(!cfg.enabled);
    CHECK(cfg.source == "config-invalid");
}

void test_top_level_array_is_invalid() {
    auto dir = make_temp_dir("il2cpp-cfg-array-");
    write_file(dir / "config.json", "[\"com.example.game\"]");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(!cfg.enabled);
    CHECK(cfg.source == "config-invalid");
}

void test_unknown_fields_are_skipped() {
    auto dir = make_temp_dir("il2cpp-cfg-unknown-");
    write_file(dir / "config.json",
               "{\"enabled\":true,\"package\":\"com.example.app\","
               "\"debug\":{\"nested\":[1,2,3,{\"flag\":true}]},\"note\":\"hi\"}");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(cfg.enabled);
    CHECK(cfg.package == "com.example.app");
    CHECK(cfg.source == "config");
}

void test_enabled_defaults_true() {
    auto dir = make_temp_dir("il2cpp-cfg-nodefault-");
    write_file(dir / "config.json", "{\"package\":\"com.example.noenabled\"}");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(cfg.enabled);
    CHECK(cfg.package == "com.example.noenabled");
}

void test_json_string_escapes() {
    auto dir = make_temp_dir("il2cpp-cfg-escape-");
    // \u0061 is 'a', so the decoded package is com.example.app.
    write_file(dir / "config.json",
               "{\"package\":\"com.example.\\u0061pp\"}");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(cfg.enabled);
    CHECK(cfg.package == "com.example.app");
}

void test_utf8_bom_ignored() {
    auto dir = make_temp_dir("il2cpp-cfg-bom-");
    write_file(dir / "config.json",
               "\xEF\xBB\xBF" "{\"package\":\"com.example.bom\"}");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(cfg.enabled);
    CHECK(cfg.package == "com.example.bom");
}

void test_legacy_valid() {
    auto dir = make_temp_dir("il2cpp-cfg-legacy-");
    write_file(dir / "target_package", "  com.legacy.game\r\n");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(cfg.enabled);
    CHECK(cfg.package == "com.legacy.game");
    CHECK(cfg.source == "legacy");
    CHECK(cfg.dump_path.empty());
}

void test_legacy_invalid() {
    auto dir = make_temp_dir("il2cpp-cfg-legacybad-");
    write_file(dir / "target_package", "not a package\n");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(!cfg.enabled);
    CHECK(cfg.source == "legacy-invalid");
}

void test_config_invalid_does_not_fall_back_to_legacy() {
    auto dir = make_temp_dir("il2cpp-cfg-nofallback-");
    write_file(dir / "config.json", "{\"enabled\":true,\"package\":\"bad package\"}");
    write_file(dir / "target_package", "com.legacy.game\n");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(!cfg.enabled);
    CHECK(cfg.source == "config-invalid");
}

void test_no_valid_default_is_disabled() {
    auto dir = make_temp_dir("il2cpp-cfg-nodesc-");
    auto cfg = load_dir(dir, "not a package");
    CHECK(!cfg.enabled);
    CHECK(cfg.source == "none");
}

void test_empty_default_is_disabled() {
    auto dir = make_temp_dir("il2cpp-cfg-emptydefault-");
    auto cfg = load_dir(dir, "");
    CHECK(!cfg.enabled);
    CHECK(cfg.source == "none");
}

void test_package_validation() {
    const char *valid[] = {
        "com.example.app",
        "a_b.c",
        "A1.B2_C",
        "com.verylongexnampleexampleexampleexampleexampleexampleapp",
    };
    for (const char *pkg : valid) {
        auto dir = make_temp_dir("il2cpp-cfg-val-");
        write_file(dir / "config.json", std::string("{\"package\":\"") + pkg + "\"}");
        auto cfg = load_dir(dir, "com.compiled.default");
        CHECK(cfg.enabled);
        CHECK(cfg.package == pkg);
    }

    const char *invalid[] = {
        "",
        "com",
        ".com.example",
        "com.example.",
        "com..example",
        "com/example",
        "com;example",
        "com example",
        "com-example",
        "com@example",
        "-com.example",
        "com.example.app\n",
    };
    for (const char *pkg : invalid) {
        auto dir = make_temp_dir("il2cpp-cfg-inval-");
        write_file(dir / "config.json", std::string("{\"package\":\"") + pkg + "\"}");
        auto cfg = load_dir(dir, "com.compiled.default");
        CHECK(!cfg.enabled);
        CHECK(cfg.source == "config-invalid");
    }

    // 256 characters, otherwise valid characters and at least one dot.
    std::string long_pkg(200, 'a');
    long_pkg += ".";
    long_pkg.append(200, 'b');
    auto dir = make_temp_dir("il2cpp-cfg-long-");
    write_file(dir / "config.json", "{\"package\":\"" + long_pkg + "\"}");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(!cfg.enabled);
    CHECK(cfg.source == "config-invalid");
}

void test_valid_dump_path() {
    auto dir = make_temp_dir("il2cpp-cfg-dumpok-");
    write_file(dir / "config.json",
               R"({"enabled":true,"package":"com.example.game","dumpPath":"/sdcard/Download/dump.cs"})");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(cfg.enabled);
    CHECK(cfg.package == "com.example.game");
    CHECK(cfg.dump_path == "/sdcard/Download/dump.cs");
    CHECK(cfg.source == "config");
}

void test_valid_dump_path_directory_and_empty() {
    auto dir = make_temp_dir("il2cpp-cfg-dumpdir-");
    write_file(dir / "config.json",
               R"({"enabled":true,"package":"com.example.game","dumpPath":"/sdcard/External/files/"})");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(cfg.enabled);
    CHECK(cfg.dump_path == "/sdcard/External/files/");

    write_file(dir / "config.json",
               R"({"enabled":true,"package":"com.example.game","dumpPath":""})");
    cfg = load_dir(dir, "com.compiled.default");
    CHECK(cfg.enabled);
    CHECK(cfg.dump_path.empty());
}

void test_invalid_dump_path_is_invalid() {
    const char *invalid[] = {
        R"("relative/path")",
        R"("/sdcard/../etc/passwd")",
        R"("/sdcard/a\"b")",
        R"("/sdcard/a\\b")",
        R"("/sdcard/a\nb")",
        R"("/sdcard/\u0000x")",
    };
    for (const char *json : invalid) {
        auto dir = make_temp_dir("il2cpp-cfg-dumpbad-");
        write_file(dir / "config.json",
                   std::string("{\"enabled\":true,\"package\":\"com.example.game\",\"dumpPath\":") +
                   json + "}");
        auto cfg = load_dir(dir, "com.compiled.default");
        CHECK(!cfg.enabled);
        CHECK(cfg.source == "config-invalid");
        CHECK(cfg.error.find("dumpPath") != std::string::npos);
    }

    std::string long_path = "/" + std::string(1024, 'a');
    auto dir = make_temp_dir("il2cpp-cfg-dumplong-");
    write_file(dir / "config.json",
               std::string("{\"enabled\":true,\"package\":\"com.example.game\",\"dumpPath\":\"") +
               long_path + "\"}");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(!cfg.enabled);
    CHECK(cfg.source == "config-invalid");
}

void test_disabled_config_clears_dump_path() {
    auto dir = make_temp_dir("il2cpp-cfg-dumpdisabled-");
    write_file(dir / "config.json",
               R"({"enabled":false,"package":"","dumpPath":"/sdcard/x"})");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(!cfg.enabled);
    CHECK(cfg.package.empty());
    CHECK(cfg.dump_path.empty());
    CHECK(cfg.source == "config");
    CHECK(cfg.error.find("disabled") != std::string::npos);
}

void test_config_directory_errors_are_not_fallbacks() {
    auto dir = make_temp_dir("il2cpp-cfg-dir-");
    // config.json is a directory: reading it must fail closed, not use legacy.
    fs::create_directory(dir / "config.json");
    write_file(dir / "target_package", "com.legacy.game\n");
    auto cfg = load_dir(dir, "com.compiled.default");
    CHECK(!cfg.enabled);
    CHECK(cfg.source == "config-error" || cfg.source == "config-invalid");
}

}  // namespace

int main() {
    test_default_when_no_config();
    test_valid_json_config();
    test_disabled_config_wins();
    test_missing_package_is_invalid();
    test_invalid_package_is_invalid();
    test_malformed_json_is_invalid();
    test_top_level_array_is_invalid();
    test_unknown_fields_are_skipped();
    test_enabled_defaults_true();
    test_json_string_escapes();
    test_utf8_bom_ignored();
    test_legacy_valid();
    test_legacy_invalid();
    test_config_invalid_does_not_fall_back_to_legacy();
    test_no_valid_default_is_disabled();
    test_empty_default_is_disabled();
    test_package_validation();
    test_valid_dump_path();
    test_valid_dump_path_directory_and_empty();
    test_invalid_dump_path_is_invalid();
    test_disabled_config_clears_dump_path();
    test_config_directory_errors_are_not_fallbacks();

    std::fprintf(stderr, "%d checks, %d failures\n", checks, failures);
    if (failures != 0) {
        return 1;
    }
    std::printf("OK: %d checks passed\n", checks);
    return 0;
}