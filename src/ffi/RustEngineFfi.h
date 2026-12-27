#pragma once

#include <cstddef>
#include <cstdint>

extern "C" {

struct CatoRarRustEngine;
struct CatoRarRustControl;

using CatoRarProgressCb = void (*)(const char* progressJson, void* userData);
using CatoRarPasswordCb = char* (*)(const char* archiveName, int retry, void* userData);
using CatoRarOverwriteCb = int (*)(const char* targetPath, uint64_t existingSize, uint64_t incomingSize, void* userData);
using CatoRarFreeHostStrCb = void (*)(char* str);

struct CatoRarFfiCallbacks {
    void* userData = nullptr;
    CatoRarProgressCb onProgress = nullptr;
    CatoRarPasswordCb onPassword = nullptr;
    CatoRarOverwriteCb onOverwrite = nullptr;
    CatoRarFreeHostStrCb freeHostString = nullptr;
};

void catorar_free_string(char* ptr);

CatoRarRustEngine* catorar_engine_new();
void catorar_engine_free(CatoRarRustEngine* engine);

CatoRarRustControl* catorar_control_new();
void catorar_control_free(CatoRarRustControl* ctrl);
void catorar_control_cancel(CatoRarRustControl* ctrl);
void catorar_control_pause(CatoRarRustControl* ctrl);
void catorar_control_resume(CatoRarRustControl* ctrl);
int catorar_control_is_cancelled(const CatoRarRustControl* ctrl);
int catorar_control_is_paused(const CatoRarRustControl* ctrl);

void catorar_harden_dll_search_order();
uint32_t catorar_crc32_buffer(const uint8_t* data, size_t len, uint32_t seed);
char* catorar_hash_buffer_json(const uint8_t* data, size_t len);
char* catorar_detect_buffer_json(const uint8_t* data, size_t len, const char* hint);
char* catorar_build_preview_json(const char* filename, const uint8_t* data, size_t len, uint64_t originalSize);
char* catorar_format_hex_dump(const uint8_t* data, size_t len, size_t maxBytes);

char* catorar_call_json(
    const CatoRarRustEngine* engine,
    const char* requestJson,
    const CatoRarRustControl* control,
    const CatoRarFfiCallbacks* callbacks);

} // extern "C"
