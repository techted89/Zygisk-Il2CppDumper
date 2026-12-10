//
// Created by Perfare on 2020/7/4.
//

#ifndef ZYGISK_IL2CPPDUMPER_GAME_H
#define ZYGISK_IL2CPPDUMPER_GAME_H

// Compiled-in default target. This is only used when the module directory has
// neither config.json nor the legacy target_package file. The WebUI / root
// shell can override it at runtime by writing config.json, so switching games
// no longer requires rebuilding the module.
#define GamePackageName "com.game.packagename"

// Alias used by the runtime config loader (older code/tests may reference the
// descriptive name).
#define DEFAULT_PACKAGE_NAME GamePackageName

#endif //ZYGISK_IL2CPPDUMPER_GAME_H
