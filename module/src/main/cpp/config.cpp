#include "config.h"

#include "log.h"

#include <fcntl.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <cstring>
#include <string>

namespace {

constexpr size_t kMaxConfigSize = 4096;

bool valid_package(const std::string &pkg) {
    if (pkg.empty() || pkg.size() > 255) return false;
    if (pkg.find('.') == std::string::npos) return false;
    if (pkg.front() == '.' || pkg.back() == '.') return false;

    // ASCII package names: dot-separated segments of A-Z/a-z/0-9/_.
    // Empty segments (leading/trailing/double dots) are rejected.
    size_t segment_start = 0;
    for (size_t i = 0; i < pkg.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(pkg[i]);
        if (c == '.') {
            if (i == segment_start) return false;
            segment_start = i + 1;
        } else if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') || c == '_') {
            // valid segment character
        } else {
            return false;
        }
    }
    return segment_start != pkg.size();
}

bool valid_dump_path(const std::string &path) {
    if (path.empty()) return true;
    if (path.size() > 1024) return false;
    if (path.front() != '/') return false;
    if (path.find('\0') != std::string::npos) return false;
    for (unsigned char c : path) {
        if (c < 0x20 || c == 0x7F) return false;
    }
    // The WebUI writes this value into JSON with a shell script; rejecting
    // quote/backslash keeps the shell parser and the C++ parser consistent.
    if (path.find('"') != std::string::npos || path.find('\\') != std::string::npos) {
        return false;
    }
    // Reject ".." path segments so a config cannot escape an intended directory.
    size_t start = 0;
    while (start < path.size()) {
        const size_t end = path.find('/', start);
        const size_t stop = (end == std::string::npos) ? path.size() : end;
        if (stop - start == 2 && path.compare(start, 2, "..") == 0) return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}

std::string trim(const std::string &input) {
    size_t begin = 0;
    while (begin < input.size() &&
           std::isspace(static_cast<unsigned char>(input[begin]))) {
        ++begin;
    }
    size_t end = input.size();
    while (end > begin &&
           std::isspace(static_cast<unsigned char>(input[end - 1]))) {
        --end;
    }
    return input.substr(begin, end - begin);
}

void strip_bom(std::string &text) {
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }
}

void append_utf8(std::string &out, unsigned cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class JsonParser {
public:
    explicit JsonParser(const std::string &text) : text_(text) {}

    bool parse_target(bool &has_enabled, bool &enabled, bool &has_package,
                      std::string &package, bool &has_dump_path,
                      std::string &dump_path, std::string &error) {
        has_enabled = false;
        enabled = false;
        has_package = false;
        package.clear();
        has_dump_path = false;
        dump_path.clear();
        error.clear();

        skip_ws();
        if (!consume('{')) {
            error = "config root is not a JSON object";
            return false;
        }
        skip_ws();
        if (consume('}')) {
            skip_ws();
            if (!eof()) {
                error = "trailing data after JSON object";
                return false;
            }
            return true;
        }

        while (true) {
            skip_ws();
            std::string key;
            if (!parse_string(key)) {
                error = "invalid object key";
                return false;
            }
            skip_ws();
            if (!consume(':')) {
                error = "expected ':' after object key";
                return false;
            }
            skip_ws();

            if (key == "package") {
                if (!parse_string(package)) {
                    error = "\"package\" must be a JSON string";
                    return false;
                }
                has_package = true;
            } else if (key == "enabled") {
                if (!parse_bool(enabled)) {
                    error = "\"enabled\" must be true or false";
                    return false;
                }
                has_enabled = true;
            } else if (key == "dumpPath") {
                if (!parse_string(dump_path)) {
                    error = "\"dumpPath\" must be a JSON string";
                    return false;
                }
                has_dump_path = true;
            } else if (!skip_value(0)) {
                error = "invalid value for unknown field \"" + key + "\"";
                return false;
            }

            skip_ws();
            if (consume('}')) break;
            if (!consume(',')) {
                error = "expected ',' or '}' in JSON object";
                return false;
            }
        }

        skip_ws();
        if (!eof()) {
            error = "trailing data after JSON object";
            return false;
        }
        return true;
    }

private:
    bool eof() const { return pos_ >= text_.size(); }

    void skip_ws() {
        while (!eof() &&
               std::isspace(static_cast<unsigned char>(text_[pos_]))) {
            ++pos_;
        }
    }

    bool consume(char c) {
        skip_ws();
        if (!eof() && text_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool parse_hex4(unsigned &value) {
        if (pos_ + 4 > text_.size()) return false;
        unsigned result = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[pos_ + static_cast<size_t>(i)];
            result <<= 4;
            if (c >= '0' && c <= '9') {
                result |= static_cast<unsigned>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                result |= static_cast<unsigned>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                result |= static_cast<unsigned>(c - 'A' + 10);
            } else {
                return false;
            }
        }
        pos_ += 4;
        value = result;
        return true;
    }

    static void append_replacement(std::string &out) {
        // U+FFFD; an invalid package name will fail validation anyway.
        out.push_back(static_cast<char>(0xEF));
        out.push_back(static_cast<char>(0xBF));
        out.push_back(static_cast<char>(0xBD));
    }

    bool parse_string(std::string &out) {
        out.clear();
        if (!consume('"')) return false;

        while (!eof()) {
            const unsigned char c = static_cast<unsigned char>(text_[pos_++]);
            if (c == '"') return true;
            if (c == '\\') {
                if (eof()) return false;
                const char esc = text_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        unsigned cp = 0;
                        if (!parse_hex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            // High surrogate: try to read a low surrogate.
                            if (eof() || text_[pos_] != '\\') {
                                append_replacement(out);
                                continue;
                            }
                            const size_t save = pos_;
                            ++pos_;  // backslash
                            if (eof() || text_[pos_] != 'u') {
                                pos_ = save;
                                append_replacement(out);
                                continue;
                            }
                            ++pos_;
                            unsigned low = 0;
                            if (!parse_hex4(low) || low < 0xDC00 || low > 0xDFFF) {
                                pos_ = save;
                                append_replacement(out);
                                continue;
                            }
                            cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                            append_replacement(out);
                            continue;
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default:
                        return false;
                }
            } else if (c < 0x20) {
                return false;  // unescaped control character
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
        return false;  // unterminated string
    }

    bool skip_string() {
        if (!consume('"')) return false;
        while (!eof()) {
            const char c = text_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (eof()) return false;
                const char esc = text_[pos_++];
                if (esc == 'u') {
                    unsigned cp = 0;
                    if (!parse_hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (eof() || text_[pos_] != '\\') return false;
                        ++pos_;
                        if (eof() || text_[pos_] != 'u') return false;
                        ++pos_;
                        unsigned low = 0;
                        if (!parse_hex4(low) || low < 0xDC00 || low > 0xDFFF) {
                            return false;
                        }
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return false;
                    }
                } else if (!(esc == '"' || esc == '\\' || esc == '/' || esc == 'b' ||
                             esc == 'f' || esc == 'n' || esc == 'r' || esc == 't')) {
                    return false;
                }
            } else if (static_cast<unsigned char>(c) < 0x20) {
                return false;
            }
        }
        return false;
    }

    bool consume_literal(const char *literal) {
        const size_t length = std::strlen(literal);
        if (text_.compare(pos_, length, literal) != 0) return false;
        pos_ += length;
        return true;
    }

    bool parse_bool(bool &out) {
        if (consume_literal("true")) {
            out = true;
            return true;
        }
        if (consume_literal("false")) {
            out = false;
            return true;
        }
        return false;
    }

    bool skip_number() {
        const size_t start = pos_;
        if (!eof() && text_[pos_] == '-') ++pos_;
        if (eof() || text_[pos_] < '0' || text_[pos_] > '9') return false;
        if (text_[pos_] == '0') {
            ++pos_;
        } else {
            while (!eof() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        if (!eof() && text_[pos_] == '.') {
            ++pos_;
            if (eof() || text_[pos_] < '0' || text_[pos_] > '9') return false;
            while (!eof() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        if (!eof() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (!eof() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
            if (eof() || text_[pos_] < '0' || text_[pos_] > '9') return false;
            while (!eof() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        return pos_ > start;
    }

    bool skip_value(int depth) {
        if (depth > 64) return false;
        skip_ws();
        if (eof()) return false;

        const char c = text_[pos_];
        if (c == '"') return skip_string();
        if (c == '{') {
            ++pos_;
            skip_ws();
            if (consume('}')) return true;
            while (true) {
                skip_ws();
                if (!skip_string()) return false;
                skip_ws();
                if (!consume(':')) return false;
                if (!skip_value(depth + 1)) return false;
                skip_ws();
                if (consume('}')) return true;
                if (!consume(',')) return false;
            }
        }
        if (c == '[') {
            ++pos_;
            skip_ws();
            if (consume(']')) return true;
            while (true) {
                if (!skip_value(depth + 1)) return false;
                skip_ws();
                if (consume(']')) return true;
                if (!consume(',')) return false;
            }
        }
        if (c == 't') return consume_literal("true");
        if (c == 'f') return consume_literal("false");
        if (c == 'n') return consume_literal("null");
        return skip_number();
    }

    const std::string &text_;
    size_t pos_ = 0;
};

enum class ReadResult { Ok, NotFound, Error };

ReadResult read_file_at(int dirfd, const char *name, std::string &out,
                        std::string &error) {
    out.clear();
    int fd = openat(dirfd, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        if (errno == ENOENT) return ReadResult::NotFound;
        error = std::strerror(errno);
        return ReadResult::Error;
    }

    char buf[512];
    for (;;) {
        const ssize_t n = read(fd, buf, sizeof buf);
        if (n > 0) {
            if (out.size() + static_cast<size_t>(n) > kMaxConfigSize) {
                close(fd);
                error = "config file is too large";
                return ReadResult::Error;
            }
            out.append(buf, static_cast<size_t>(n));
        } else if (n == 0) {
            close(fd);
            return ReadResult::Ok;
        } else {
            if (errno == EINTR) continue;
            close(fd);
            error = std::strerror(errno);
            return ReadResult::Error;
        }
    }
}

}  // namespace

TargetConfig load_target_config(int module_dir_fd, const char *compiled_default) {
    TargetConfig cfg;

    auto fail = [&](const char *source, const std::string &error) {
        cfg.enabled = false;
        cfg.package.clear();
        cfg.dump_path.clear();
        cfg.source = source;
        cfg.error = error;
        LOGE("%s: %s", source, error.c_str());
        return cfg;
    };

    if (module_dir_fd < 0) {
        return fail("config-error", "invalid module directory fd");
    }

    std::string text;
    std::string error;
    ReadResult result = read_file_at(module_dir_fd, "config.json", text, error);
    if (result == ReadResult::Ok) {
        strip_bom(text);

        bool has_enabled = false;
        bool enabled = false;
        bool has_package = false;
        bool has_dump_path = false;
        std::string package;
        std::string dump_path;
        JsonParser parser(text);
        if (!parser.parse_target(has_enabled, enabled, has_package, package,
                                 has_dump_path, dump_path, error)) {
            return fail("config-invalid", error);
        }

        if (has_enabled && !enabled) {
            cfg.enabled = false;
            cfg.package.clear();
            cfg.dump_path.clear();
            cfg.source = "config";
            cfg.error = "target disabled by config.json";
            LOGI("target disabled by config.json");
            return cfg;
        }
        if (!has_package || !valid_package(package)) {
            return fail("config-invalid",
                        has_package ? "invalid package name" : "missing package name");
        }

        if (has_dump_path && !valid_dump_path(dump_path)) {
            return fail("config-invalid", "invalid dumpPath");
        }

        cfg.enabled = true;
        cfg.package = package;
        cfg.dump_path = dump_path;
        cfg.source = "config";
        LOGI("target package: %s (config.json)", package.c_str());
        if (!cfg.dump_path.empty()) {
            LOGI("dump path: %s", cfg.dump_path.c_str());
        }
        return cfg;
    }
    if (result == ReadResult::Error) {
        return fail("config-error", error);
    }

    // config.json is absent; support the legacy plain-text file.
    std::string legacy;
    result = read_file_at(module_dir_fd, "target_package", legacy, error);
    if (result == ReadResult::Ok) {
        const std::string package = trim(legacy);
        if (valid_package(package)) {
            cfg.enabled = true;
            cfg.package = package;
            cfg.source = "legacy";
            LOGI("target package: %s (target_package)", package.c_str());
            return cfg;
        }
        return fail("legacy-invalid", "invalid package name in target_package");
    }
    if (result == ReadResult::Error) {
        return fail("legacy-error", error);
    }

    // No config at all: fall back to the package compiled into the module.
    if (compiled_default != nullptr && valid_package(compiled_default)) {
        cfg.enabled = true;
        cfg.package = compiled_default;
        cfg.source = "default";
        LOGI("target package: %s (compiled default)", compiled_default);
        return cfg;
    }

    cfg.enabled = false;
    cfg.source = "none";
    cfg.error = "no config.json/target_package and no valid compiled default";
    LOGE("%s", cfg.error.c_str());
    return cfg;
}