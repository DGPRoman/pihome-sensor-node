#pragma once
#include <stdbool.h>
#include "settings.h"

/* Joins the configured network and keeps rejoining it. */
void net_start(const settings_t *s);
bool net_wait(int timeout_ms);
bool net_connected(void);
