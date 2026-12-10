# Zygisk-Il2CppDumper
Zygisk版Il2CppDumper，在游戏运行时dump il2cpp数据，可以绕过保护，加密以及混淆。

## 目标应用（v2.1.0+）

模块现在**运行时只针对一个 Android 包**。可以通过模块 WebUI（KernelSU / APatch / FolkPatch）或 root
shell 随时更换目标，无需重新编译模块。

### WebUI（KernelSU / APatch / FolkPatch）

1. 安装模块（KernelSU/APatch/FolkPatch；Magisk 24+ 也能运行，但没有内置 WebUI）。
2. 打开模块的 **WebUI** 页面。
3. 从列表中选择游戏（或输入包名），点击 **Save**。
4. 强制停止游戏并重新启动。`dump.cs` 会生成在
   `/data/data/<package>/files/dump.cs`；也可在下面自定义路径。

页面会显示当前目标、来源、预期 dump 路径和更新时间，并提供 **Disable**（停止注入）、
**Reset**（移除覆盖、回到编译默认值）、刷新包列表和强制停止等功能。

#### 自定义 dump 路径

WebUI 有一个可选的 **Dump path**（dump 路径）字段。留空时使用默认的
`/data/data/<package>/files/dump.cs`；填写绝对路径即可把 dump 写入其他位置。
结尾带斜杠、或指向已存在目录的路径，会写入 `<path>/dump.cs`；其他值作为精确的文件名。
父目录必须已存在且可被 app 写入（例如 `/sdcard` 或 app 的外部文件目录）——模块不会创建目录。
WebUI 会拒绝相对路径、引号、反斜杠、换行、控制字符、`..` 段以及超过 1024 字符的路径；
无效路径会使目标失效，而不是回退。

root shell：
```sh
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh set com.example.game /sdcard/Download/dump.cs'
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh path com.example.game'
```
`path` 会实际输出将要写入的文件（目录会追加 `dump.cs`）。不带路径的 `set` 保留原有自定义路径；
`set ... ''` 清空并回到默认。

> **FolkPatch/APatch 提示：**这些管理器使用 APM 模块，自带的不是 Magisk 风格的 Zygisk。
> 本模块是 Zygisk 模块，需要 Zygisk 提供程序（例如 OnyxZygisk）才能把
> `zygisk/*.so` 注入到应用中。没有提供程序时模块会装上但完全不注入，排查目标配置前
> 请先确认这一点。

### WebUI 桥接兼容性

页面兼容 KernelSU、APatch、FolkPatch 的多种桥接方式：`exec(cmd)` 返回字符串
（APatch/FolkPatch）、`exec(cmd, callback)` 与 `exec(cmd, options, callback)`
（KernelSU）。它会优先通过 `moduleInfo()` 找到模块目录（回退到
`/data/adb/modules/zygisk_il2cppdumper`），并通过 `pm.listPackages`/`listPackages`
列出应用；不支持时回退到 `webui.sh list-json`（单行 JSON 数组），因为某些 WebView
桥接只保留多行命令的最后一行。

### Root shell

```sh
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh set com.example.game'
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh set com.example.game /sdcard/Download/dump.cs'
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh path com.example.game'
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh get'
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh clear'   # 禁用目标
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh reset'   # 移除覆盖
su -c 'sh /data/adb/modules/zygisk_il2cppdumper/webui.sh list user'
```

WebUI 后端是小的白名单命令（`get|set|clear|reset|sync|list|list-json|force-stop|path`），不是通用
shell 执行器。包名会校验，写入是原子的。

### 配置文件与优先级

- 当前配置：`/data/adb/modules/zygisk_il2cppdumper/config.json`，模块通过 Zygisk 的
  module-dir fd 在 `preAppSpecialize()` 时读取。
- 持久备份：`/data/adb/zygisk_il2cppdumper/config.json`（0600），模块更新后仍存在，由
  `post-fs-data.sh`、`customize.sh` 或 `webui.sh sync` 恢复。

```json
{"version":1,"enabled":true,"package":"com.example.game","dumpPath":"/sdcard/Download/dump.cs","updatedAt":1700000000,"updatedBy":"webui"}

`dumpPath` 可选；留空或省略表示默认 `/data/data/<package>/files/dump.cs`。
```

优先级：有效的 `config.json` → 遗留 `target_package`（仅当没有 `config.json` 时）→ 编译
默认的 `game.h` 中 `GamePackageName`（别名 `DEFAULT_PACKAGE_NAME`）。

失败关闭：配置缺失、禁用或无效时都不会注入到别的应用；`config.json` 无效会使该次启动
禁用目标（并记录日志），不会回退。`dumpPath` 采用同一套校验：相对路径、引号、反斜杠、控制
字符、`..` 段或过长路径都会使整个配置无效。只有两者都不存在且编译默认值有效时才使用编译默认值。

修改目标后需要下次启动该应用时生效（Zygisk `preAppSpecialize`）。请先强制停止游戏，
避免旧进程继续运行。

## 编译

- 运行 `:module:assembleRelease`（Gradle wrapper；JDK 17、Android SDK platform 32、
  build-tools 32.0.0、NDK 25.2.9519653）。zip 生成在
  `out/zygisk-il2cppdumper-v2.1.0-release.zip`，包含所有 ABI
  （`arm64-v8a`、`armeabi-v7a`、`x86`、`x86_64`）以及 `webroot/` 和辅助脚本。
- GitHub Actions：可选的 `package_name` 输入只用作 `game.h` 中的编译默认值。留空则使用
  占位默认值，目标可在运行时通过 WebUI/shell 选择。设备上任何有效的 `config.json` 都会
  覆盖编译默认值。
- Android Studio：运行 `:module:assembleRelease`（wrapper 脚本需可执行）。

### 宿主测试（无需设备）

```sh
./build/config_test        # 配置解析/校验测试
sh tests/test_webui.sh     # WebUI 后端 CLI 测试
node tests/test_webui_bridge.js  # 桥接形状/选择测试
node tests/test_webui_ui.js      # WebUI DOM/桥接冒烟测试
```

`build/config_test` 构建方式：

```sh
g++ -std=c++20 -I module/src/main/cpp -Itests/stub \
    tests/config_test.cpp module/src/main/cpp/config.cpp -o build/config_test
```

## 使用

1. 安装 [Magisk](https://github.com/topjohnwu/Magisk) v24 或更高版本并开启 Zygisk
   （或使用 KernelSU/APatch）。
2. 安装编译好的模块。
3. 设置目标包（WebUI 或 shell，见上）。
4. 启动游戏，`dump.cs` 会出现在配置的路径（默认 `/data/data/<package>/files/dump.cs`，
   或上面自定义的路径）。

### 排障

- **安装了但完全不注入：** FolkPatch/APatch 上通常缺少 Zygisk 提供程序/未启用（本模块是
  Zygisk 模块；FolkPatch/APatch 使用 APM 模块，且不自带 Zygisk）。先确认提供程序，再确认
  模块是否启用。
- **WebUI 保存失败或列表为空：** 管理器桥接可能不暴露 `moduleInfo`/`pm.listPackages`；使用
  上面的 root shell 命令（或 `webui.sh list-json`）。
- **改了目标但旧游戏仍在运行：** 先强制停止应用再启动；目标在 `preAppSpecialize()` 读取，
  已运行进程保持旧行为。
- **没有 `dump.cs` 或路径不对：** 用 `webui.sh path <package>` 查看实际文件，确认父目录存在
  且 app 可写；模块不会创建目录。无效自定义路径会被拒绝（或使 config 无效），不会静默回退
  到默认。用 `webui.sh get` 确认目标已启用且包名正确，强制停止并重启游戏，查看模块/Zygisk
  日志。配置无效或已禁用时会失败关闭并记录日志，不会转而 dump 其他应用。
- **`config.json` 无效：** 修复或删除它，并用 `webui.sh reset`（或 `sync` 恢复备份）；模块
  不会回退到其他应用。