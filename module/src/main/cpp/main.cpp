#include <cerrno>
#include <cstring>
#include <string>
#include <thread>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "config.h"
#include "game.h"
#include "hack.h"
#include "log.h"
#include "zygisk.hpp"

using zygisk::Api;
using zygisk::AppSpecializeArgs;

class MyModule : public zygisk::ModuleBase {
public:
    void onLoad(Api *api, JNIEnv *env) override {
        this->api = api;
        this->env = env;
    }

    void preAppSpecialize(AppSpecializeArgs *args) override {
        if (api == nullptr || env == nullptr) {
            LOGE("Zygisk API/JNI not available");
            return;
        }

        auto package_name = env->GetStringUTFChars(args->nice_name, nullptr);
        auto app_data_dir = env->GetStringUTFChars(args->app_data_dir, nullptr);
        if (package_name == nullptr || app_data_dir == nullptr) {
            LOGE("failed to read app specialize args");
            if (package_name != nullptr) {
                env->ReleaseStringUTFChars(args->nice_name, package_name);
            }
            if (app_data_dir != nullptr) {
                env->ReleaseStringUTFChars(args->app_data_dir, app_data_dir);
            }
            api->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        preSpecialize(package_name, app_data_dir);

        env->ReleaseStringUTFChars(args->nice_name, package_name);
        env->ReleaseStringUTFChars(args->app_data_dir, app_data_dir);
    }

    void postAppSpecialize(const AppSpecializeArgs *) override {
        if (!enable_hack) return;

        std::thread hack_thread(hack_prepare, game_data_dir, dump_path, data, length);
        hack_thread.detach();
    }

private:
    Api *api = nullptr;
    JNIEnv *env = nullptr;

    bool enable_hack = false;
    std::string game_data_dir;
    std::string dump_path;
    void *data = nullptr;
    size_t length = 0;

    void preSpecialize(const char *package_name, const char *app_data_dir) {
        const int module_dir_fd = api->getModuleDir();
        const TargetConfig target =
                load_target_config(module_dir_fd, DEFAULT_PACKAGE_NAME);

        if (!target.enabled || target.package.empty() ||
            strcmp(package_name, target.package.c_str()) != 0) {
            LOGD("skip %s (target: %s)", package_name,
                 target.enabled ? target.package.c_str() : "<disabled>");
            if (module_dir_fd >= 0) close(module_dir_fd);
            api->setOption(zygisk::Option::DLCLOSE_MODULE_LIBRARY);
            return;
        }

        LOGI("detect game: %s (source: %s)", package_name, target.source.c_str());

        enable_hack = true;
        game_data_dir = app_data_dir;
        dump_path = target.dump_path;
        if (!dump_path.empty()) {
            LOGI("custom dump path: %s", dump_path.c_str());
        }

        // On 32-bit x86/x86_64 the app may execute ARM code through a native
        // bridge; load the matching arm library from the module directory for
        // that path. On ARM/aarch64 the module's own ABI loads libil2cpp
        // directly, so no extra mapping is needed.
        const char *arm_lib = nullptr;
#if defined(__i386__)
        arm_lib = "zygisk/armeabi-v7a.so";
#elif defined(__x86_64__)
        arm_lib = "zygisk/arm64-v8a.so";
#endif

        if (arm_lib != nullptr) {
            if (module_dir_fd < 0) {
                LOGE("missing module dir fd; cannot load %s", arm_lib);
                enable_hack = false;
                return;
            }

            int fd = openat(module_dir_fd, arm_lib, O_RDONLY | O_CLOEXEC);
            if (fd < 0) {
                LOGW("Unable to open %s: %s", arm_lib, std::strerror(errno));
                close(module_dir_fd);
                enable_hack = false;
                return;
            }

            struct stat sb {};
            if (fstat(fd, &sb) != 0 || sb.st_size <= 0) {
                LOGW("Unable to stat %s", arm_lib);
                close(fd);
                close(module_dir_fd);
                enable_hack = false;
                return;
            }

            length = static_cast<size_t>(sb.st_size);
            data = mmap(nullptr, length, PROT_READ, MAP_PRIVATE, fd, 0);
            close(fd);
            if (data == MAP_FAILED) {
                LOGW("Unable to mmap %s", arm_lib);
                data = nullptr;
                length = 0;
                close(module_dir_fd);
                enable_hack = false;
                return;
            }
        }

        if (module_dir_fd >= 0) close(module_dir_fd);
    }
};

REGISTER_ZYGISK_MODULE(MyModule)