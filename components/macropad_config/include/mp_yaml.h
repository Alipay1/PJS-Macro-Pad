/*
 * Strict parser for the YAML subset used by macropad.yaml.
 *
 * The whole document is read into an immutable node tree before any
 * validation happens. Only these constructs are accepted:
 *
 *   - block mappings and block sequences, nested by indentation
 *   - flow mappings and flow sequences on one line
 *   - plain, single-quoted and double-quoted scalars
 *   - comments starting with '#' after whitespace
 *
 * Anchors, aliases, tags, block scalars, merge keys, explicit keys,
 * multiple documents and tab indentation are rejected with a position.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MP_YAML_NULL,
    MP_YAML_SCALAR,
    MP_YAML_MAP,
    MP_YAML_SEQ,
} mp_yaml_type_t;

typedef struct mp_yaml_node mp_yaml_node;

typedef struct {
    char *key;
    mp_yaml_node *value;
    int line;
    int col;
} mp_yaml_pair_t;

struct mp_yaml_node {
    mp_yaml_type_t type;
    int line;
    int col;
    char *scalar;
    size_t scalar_len;
    bool quoted;
    size_t count;
    mp_yaml_pair_t *pairs;
    mp_yaml_node **items;
};

typedef struct {
    int line;
    int col;
    char message[192];
} mp_yaml_error_t;

typedef struct mp_yaml_doc mp_yaml_doc;

esp_err_t mp_yaml_parse(const char *text, size_t len, mp_yaml_doc **out, mp_yaml_error_t *err);
void mp_yaml_free(mp_yaml_doc *doc);

const mp_yaml_node *mp_yaml_root(const mp_yaml_doc *doc);
const mp_yaml_node *mp_yaml_map_get(const mp_yaml_node *map, const char *key);
const char *mp_yaml_type_name(mp_yaml_type_t type);

#ifdef __cplusplus
}
#endif
