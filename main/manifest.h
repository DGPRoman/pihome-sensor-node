#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The hub's firmware offer. Pure apart from cJSON, so it is host-tested. */
typedef struct {
    char version[32]; /* the size of esp_app_desc_t.version */
    char project[32];
    uint8_t sha256[32];
    int size;
} manifest_t;

/* Fills `m` from the manifest JSON; false if anything is missing or malformed. */
bool manifest_parse(const char *json, manifest_t *m);
