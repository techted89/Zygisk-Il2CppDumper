# Zygisk-Il2CppDumper
Il2CppDumper with Zygisk, dump il2cpp data at runtime, can bypass protection, encryption and obfuscation.

中文说明请戳[这里](README.zh-CN.md)

## Target app (v2.1.0+)

The module targets **exactly one Android package at runtime**. The target can be changed
from the module WebUI (KernelSU / APatch / FolkPatch) or with a root shell, so you can switch the
dumped game without rebuilding the module.

### WebUI (KernelSU / APatch / FolkPatch)

1. Install the module (KernelSU/APatch/FolkPatch; Magisk 24+ also runs it but has no built-in WebUI).
2. Open the module's **WebUI** page.
3. Pick the app from the list (or type its package name) and tap **Save**.
4. Force-stop the game and start it again. `dump.cs` is written to
   `/data/data/<package>/files/dump.cs`; set a custom path below to change that.

The page shows the current target, where it came from, the expected dump path and the
last update time. It also supports **Disable** (stop injecting), **Reset** (remove the
override so the compiled default applies), package list refresh and force-stop.

#### Custom dump path

The WebUI has an optional **Dump path** field. Leave it empty for the default
`/data/data/<package>/files/dump.cs`; enter an absolute path to write the dump somewhere
else. A trailing slash, or a path that names an existing directory, writes
`<path>/dump.cs`; any other value is used as the exact file name. The parent directory must
already exist and be writable by the app (for example `/sdcard` or the app's external files
directory) — the module does not create directories. The WebUI rejects relative paths,
quotes, backslashes, newlines, control characters, `..` segments and paths longer than 1024
characters, and an invalid path disables the target instead of falling back.

From a root shell:
```sh
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh set com.example.game /sdcard/Download/dump.cs'
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh path com.example.game'
```
`path` prints the file that will actually be written (including the appended `dump.cs` for a
directory). `set` without a path preserves the previous custom path; `set ... ''` clears it
and returns to the default.

> **FolkPatch/APatch note:** these managers use APM modules and do not ship Magisk-style
> Zygisk. This module is a Zygisk module, so it needs a Zygisk provider (for example
> OnyxZygisk) to load `zygisk/*.so` into apps. Without one, the module installs but never
> injects — check that before debugging the target configuration.

### WebUI bridge compatibility

The page supports the bridge shapes used by KernelSU, APatch and FolkPatch:
`exec(cmd)` returning stdout as a string (APatch/FolkPatch), `exec(cmd, callback)` and
`exec(cmd, options, callback)` (KernelSU). It resolves the module directory through
`moduleInfo()` when available (falling back to `/data/adb/modules/zygisk_il2cppdumper`)
and lists apps through `pm.listPackages`/`listPackages`, falling back to
`webui.sh list-json` — a single-line JSON array, because some WebView bridges keep only
the last line of multi-line output.

### Root shell

```sh
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh set com.example.game'
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh set com.example.game /sdcard/Download/dump.cs'
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh path com.example.game'
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh get'
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh clear'   # disable target
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh reset'   # remove override
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh list user'
```

The WebUI backend is a small allow-list (`get|set|clear|reset|sync|list|list-json|force-stop|path`),
not a general shell executor. Package names are validated and writes are atomic.

### Config file and precedence

- Active: `/data/adb/modules/zygisk_il2cppdumper/config.json` — read by the module through
  Zygisk's module-dir fd in `preAppSpecialize()`.
- Persistent backup: `/data/adb/zygisk_il2cppdumper/config.json` (mode 0600) — survives
  module updates and is restored by `post-fs-data.sh`, `customize.sh` or `webui.sh sync`.

```json
{"version":1,"enabled":true,"package":"com.example.game","dumpPath":"/sdcard/Download/dump.cs","updatedAt":1700000000,"updatedBy":"webui"}

`dumpPath` is optional; an empty value (or an omitted key) means the default
`/data/data/<package>/files/dump.cs`.
```

Resolution order: valid `config.json` → legacy `target_package` (only when `config.json`
is absent) → compiled `GamePackageName` (a.k.a. `DEFAULT_PACKAGE_NAME`) in `game.h`.

Fail-closed: a missing, disabled or invalid config never injects into a different app.
An invalid `config.json` disables the target for that launch (logged) instead of falling
back. The same validation applies to `dumpPath`: relative paths, quotes, backslashes,
control characters, `..` segments and over-long paths invalidate the whole config. Only when
neither `config.json` nor a valid legacy `target_package` exists does the compiled default
apply.

Changing the target takes effect the next time the app starts (Zygisk `preAppSpecialize`).
Force-stop the app first so an old process is not kept running.

## Build

- Run `:module:assembleRelease` (Gradle wrapper; JDK 17, Android SDK platform 32,
  build-tools 32.0.0, NDK 25.2.9519653). The zip is written to
  `out/zygisk-il2cppdumper-v2.1.0-release.zip` and contains all
  ABIs (`arm64-v8a`, `armeabi-v7a`, `x86`, `x86_64`) plus `webroot/` and the helper
  scripts.
- GitHub Actions: the optional `package_name` input is used only as the compiled default
  in `game.h`. Leave it empty to ship the placeholder default and choose the target at
  runtime with the WebUI/shell. A compiled default is overridden by any valid
  `config.json` on the device.
- Android Studio: run `:module:assembleRelease` (the wrapper script must be executable).

### Host-side tests (no device required)

```sh
./build/config_test        # config resolution/validation tests
sh tests/test_webui.sh     # WebUI backend CLI tests
node tests/test_webui_bridge.js  # bridge shape/selection tests
node tests/test_webui_ui.js      # WebUI DOM/bridge smoke tests
```

`build/config_test` is rebuilt with:

```sh
g++ -std=c++20 -I module/src/main/cpp -Itests/stub \
    tests/config_test.cpp module/src/main/cpp/config.cpp -o build/config_test
```

## Use

1. Install [Magisk](https://github.com/topjohnwu/Magisk) v24 or later and enable Zygisk
   (or use KernelSU/APatch).
2. Build/install the module.
3. Set the target package (WebUI or shell, see above).
4. Start the game; `dump.cs` appears in the configured path
   (default `/data/data/<package>/files/dump.cs`, or the custom path set above).

### Troubleshooting

- **Module installs but never injects:** on FolkPatch/APatch this usually means no Zygisk
  provider is installed/enabled (this is a Zygisk module; FolkPatch/APatch use APM modules
  and do not ship Zygisk). Check the provider first, then the module enable state.
- **WebUI Save fails or the package list is empty:** the manager's bridge may not expose
  `moduleInfo`/`pm.listPackages`; use the root-shell commands above (or `webui.sh list-json`).
- **Target changes but the old game keeps running:** force-stop the app before starting it;
  the target is read in `preAppSpecialize()`, so the running process keeps its old behavior.
- **No `dump.cs`:** confirm `webui.sh get` shows the intended enabled package, force-stop and
  restart the game, and check the module/Zygisk logs. An invalid or disabled config is
  fail-closed and logs instead of dumping another app.
- **No `dump.cs` at the expected path:** run `webui.sh path <package>` to see the resolved
  file, then confirm the parent directory exists and is writable by the app. The module does
  not create directories; use a path such as `/sdcard/Download` or the app's external files
  directory. An invalid custom path is rejected (or makes the config invalid) rather than
  silently falling back to the default.
- **Invalid `config.json`:** fix or remove it and use `webui.sh reset` (or `sync` to restore
  the backup); the module will not fall back to another package.