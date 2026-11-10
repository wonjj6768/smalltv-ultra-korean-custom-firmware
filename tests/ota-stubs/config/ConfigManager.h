#pragma once
struct ConfigManager {
    bool backupOk = true;
    unsigned backups = 0;
    bool backupForFilesystemUpdate() { ++backups; return backupOk; }
};
