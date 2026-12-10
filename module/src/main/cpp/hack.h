//
// Created by Perfare on 2020/7/4.
//

#ifndef ZYGISK_IL2CPPDUMPER_HACK_H
#define ZYGISK_IL2CPPDUMPER_HACK_H

#include <stddef.h>
#include <string>

// game_data_dir is the app's data dir; dump_path is the configured output
// file/directory. An empty dump_path means <game_data_dir>/files/dump.cs.
void hack_prepare(std::string game_data_dir, std::string dump_path, void *data, size_t length);

#endif //ZYGISK_IL2CPPDUMPER_HACK_H
