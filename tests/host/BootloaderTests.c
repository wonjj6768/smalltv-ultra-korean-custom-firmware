/* Run the SDK's real copy/decompression/state machine against a flash adapter. */
#include <assert.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "flash.h"
#include "eboot_command.h"

static unsigned char flash[0x400000];
static struct eboot_command command;
static int command_valid, loaded, reset, erases, writes;
static int fail_erase = -1;
static int fail_write = -1;
static uint32_t load_address, wdt_mode, wdt_arg1, wdt_arg2;
static uint32_t stage_address;
static jmp_buf exit_boot;
extern int eboot_run(void);

void ets_putc(char c) { (void)c; }
int ets_printf(const char* format, ...) { (void)format; return 0; }
void ets_wdt_disable(void) {}
void host_wdt_enable_no_args(void) { wdt_mode = wdt_arg1 = wdt_arg2 = 0; }
void ets_wdt_enable(uint32_t mode, uint32_t arg1, uint32_t arg2) {
    wdt_mode = mode; wdt_arg1 = arg1; wdt_arg2 = arg2;
}
void host_reset(void) { reset = 1; longjmp(exit_boot, 1); }
int host_load(uint32_t address) {
    loaded = 1; load_address = address; longjmp(exit_boot, 1); return 0;
}
int SPIRead(uint32_t address, void* dest, size_t count) {
    if (address > sizeof(flash) || count > sizeof(flash) - address) return 1;
    memcpy(dest, flash + address, count); return 0;
}
int SPIWrite(uint32_t address, void* source, size_t count) {
    if (address > sizeof(flash) || count > sizeof(flash) - address || writes++ == fail_write) return 1;
    for (size_t index = 0; index < count; ++index) assert(flash[address + index] == 0xff);
    memcpy(flash + address, source, count); return 0;
}
int SPIEraseSector(uint32_t sector) {
    if (sector >= sizeof(flash) / FLASH_SECTOR_SIZE || erases++ == fail_erase) return 1;
    memset(flash + sector * FLASH_SECTOR_SIZE, 0xff, FLASH_SECTOR_SIZE); return 0;
}
int eboot_command_read(struct eboot_command* dest) {
    if (!command_valid) return 1;
    memcpy(dest, &command, sizeof(command)); return 0;
}
void eboot_command_clear(void) { command_valid = 0; }

static void boot(void) {
    loaded = reset = 0;
    if (!setjmp(exit_boot)) eboot_run();
}
static unsigned char* read_file(const char* path, size_t* length) {
    FILE* file = fopen(path, "rb"); assert(file);
    assert(fseek(file, 0, SEEK_END) == 0);
    long size = ftell(file); assert(size > 0);
    *length = (size_t)size; rewind(file);
    unsigned char* bytes = malloc(*length); assert(bytes);
    assert(fread(bytes, 1, *length, file) == *length); fclose(file); return bytes;
}
static void stage(const unsigned char* app, size_t app_size,
                  const unsigned char* image, size_t image_size, uint32_t destination) {
    memset(flash, 0x72, sizeof(flash));
    memcpy(flash, app, app_size);
    memset(flash + stage_address, 0xff, 0x200000 - stage_address);
    memcpy(flash + stage_address, image, image_size);
    memset(&command, 0, sizeof(command));
    command.action = ACTION_COPY_RAW;
    command.args[0] = stage_address; command.args[1] = destination; command.args[2] = (uint32_t)image_size;
    command_valid = 1; erases = writes = 0; fail_erase = fail_write = -1;
}

int main(int argc, char** argv) {
    assert(argc == 5);
    const int baseline = strcmp(argv[4], "baseline") == 0;
    size_t app_size, raw_size, gzip_size;
    unsigned char* app = read_file(argv[1], &app_size);
    unsigned char* raw = read_file(argv[2], &raw_size);
    unsigned char* gzip = read_file(argv[3], &gzip_size);
    stage_address = (uint32_t)((app_size + 4095) & ~(size_t)4095) + 4096;
    assert(app_size < 0x200000 - stage_address && raw_size == 0x1fa000 && gzip_size < 0x200000 - stage_address);

    stage(app, app_size, app, app_size, 0);
    boot(); assert(loaded && !reset && load_address == 0 && !command_valid);
    assert(memcmp(flash, app, app_size) == 0);

    stage(app, app_size, gzip, gzip_size, 0x200000);
    boot(); assert(loaded && !reset && !command_valid);
    assert(load_address == (baseline ? 0x200000U : 0U));
    assert(memcmp(flash + 0x200000, raw, raw_size) == 0);
    assert(memcmp(flash, app, app_size) == 0);
    assert(writes == (int)(raw_size / FLASH_SECTOR_SIZE));
    for (size_t offset = 0x3fa000; offset < sizeof(flash); ++offset) assert(flash[offset] == 0x72);
    if (!baseline) assert(wdt_mode == 4 && wdt_arg1 == 12 && wdt_arg2 == 12);

    /* Copy failure must clear the RTC command and permit the application at zero. */
    for (int operation = 0; operation < 2; ++operation) {
        for (int position = 0; position < 3; ++position) {
            stage(app, app_size, gzip, gzip_size, 0x200000);
            int failure = position == 0 ? 0 : position == 1 ? 252 : 505;
            if (operation == 0) fail_erase = failure;
            else fail_write = failure;
            boot(); assert(reset && !loaded && !command_valid);
            boot(); assert(loaded && !reset && load_address == 0);
            assert(memcmp(flash, app, app_size) == 0);
        }
    }
    free(app); free(raw); free(gzip);
    puts(baseline ? "Baseline reproduced: filesystem copy is correct, but boot jumps to filesystem address."
                  : "Bootloader passed: real firmware/gzip FS copy, application handoff, watchdog, journal and failure recovery.");
    return 0;
}
