#pragma once
#include <cstdint>
enum action_t { ACTION_COPY_RAW = 1, ACTION_LOAD_APP = -1 };
struct eboot_command { uint32_t magic = 0; action_t action = ACTION_COPY_RAW; uint32_t args[29]{}; uint32_t crc32 = 0; };
inline eboot_command testCommand;
inline bool testCommandQueued = false;
inline unsigned testCommandWrites = 0;
inline int eboot_command_read(eboot_command* command) { *command = testCommand; return testCommandQueued ? 0 : 1; }
inline void eboot_command_write(eboot_command* command) { testCommand = *command; testCommandQueued = true; ++testCommandWrites; }
inline void eboot_command_clear() { testCommandQueued = false; }
