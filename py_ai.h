#pragma once

#include <stddef.h>

#define PY_AI_MAX_OUT 32768

// Loads embedded Python runtime and model (may take time / download weights).
// Returns 0 on success, -1 on failure.
int py_ai_init(void);

void py_ai_shutdown(void);

// Rewrites `text` using synonym substitution. `tone` is currently ignored (kept for API compatibility).
// Returns 0 on success, -1 on failure.
int py_ai_synonym_rewrite(const char* tone, const char* text, char* out, size_t out_cap);
