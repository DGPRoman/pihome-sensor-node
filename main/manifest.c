#include "manifest.h"

#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

static bool parse_hex(const char *hex, uint8_t *out, size_t n)
{
    if (strlen(hex) != n * 2) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        char b[3] = {hex[2 * i], hex[2 * i + 1], 0};
        char *end;
        out[i] = (uint8_t)strtoul(b, &end, 16);
        if (*end || !b[0] || b[0] == '+' || b[0] == '-' || b[0] == ' ') {
            return false;
        }
    }
    return true;
}

bool manifest_parse(const char *body, manifest_t *m)
{
    cJSON *root = cJSON_Parse(body);
    if (!root) {
        return false;
    }
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "version");
    const cJSON *project = cJSON_GetObjectItemCaseSensitive(root, "project");
    const cJSON *sha = cJSON_GetObjectItemCaseSensitive(root, "sha256");
    const cJSON *size = cJSON_GetObjectItemCaseSensitive(root, "size");
    bool ok = cJSON_IsString(version) && cJSON_IsString(project) && cJSON_IsString(sha) && cJSON_IsNumber(size) &&
              version->valuestring[0] && strlen(version->valuestring) < sizeof(m->version) &&
              strlen(project->valuestring) < sizeof(m->project) && parse_hex(sha->valuestring, m->sha256, 32) &&
              size->valuedouble >= 1 && size->valuedouble <= 16 * 1024 * 1024;
    if (ok) {
        strlcpy(m->version, version->valuestring, sizeof(m->version));
        strlcpy(m->project, project->valuestring, sizeof(m->project));
        m->size = (int)size->valuedouble;
    }
    cJSON_Delete(root);
    return ok;
}
