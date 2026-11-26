// environment.c - Runtime environment (variable scope) for RHelix

#include "environment.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define INITIAL_CAPACITY 8

// === Lifecycle ===

Environment* env_create(Environment* parent) {
    Environment* env = (Environment*)malloc(sizeof(Environment));
    if (!env) return NULL;

    env->bindings = (Binding*)malloc(sizeof(Binding) * INITIAL_CAPACITY);
    if (!env->bindings) {
        free(env);
        return NULL;
    }

    env->count = 0;
    env->capacity = INITIAL_CAPACITY;
    env->refcount = 1;
    env->parent = parent;
    env_retain(parent);  // A child keeps its parent alive
    return env;
}

void env_retain(Environment* env) {
    if (env) env->refcount++;
}

void env_destroy(Environment* env) {
    if (!env) return;
    if (--env->refcount > 0) return;  // Still in use (e.g., by a closure)

    Environment* parent = env->parent;

    for (int i = 0; i < env->count; i++) {
        free(env->bindings[i].name);
        value_destroy(&env->bindings[i].value);
    }
    free(env->bindings);
    free(env);

    env_destroy(parent);  // Release our reference on the parent
}

// === Helpers ===

static int find_local(Environment* env, const char* name) {
    for (int i = 0; i < env->count; i++) {
        if (strcmp(env->bindings[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static bool grow_if_needed(Environment* env) {
    if (env->count < env->capacity) return true;

    int new_capacity = env->capacity * 2;
    Binding* new_bindings = (Binding*)realloc(
        env->bindings, sizeof(Binding) * new_capacity);
    if (!new_bindings) return false;

    env->bindings = new_bindings;
    env->capacity = new_capacity;
    return true;
}

// === Operations ===

void env_define(Environment* env, const char* name, Value value) {
    if (!env || !name) {
        value_destroy(&value);
        return;
    }

    int existing = find_local(env, name);
    if (existing >= 0) {
        value_destroy(&env->bindings[existing].value);
        env->bindings[existing].value = value;
        return;
    }

    if (!grow_if_needed(env)) {
        value_destroy(&value);
        return;
    }

    env->bindings[env->count].name = strdup(name);
    env->bindings[env->count].value = value;
    env->count++;
}

Value* env_get(Environment* env, const char* name) {
    if (!env || !name) return NULL;
    for (Environment* current = env; current; current = current->parent) {
        int idx = find_local(current, name);
        if (idx >= 0) return &current->bindings[idx].value;
    }
    return NULL;
}

Value* env_get_local(Environment* env, const char* name) {
    if (!env || !name) return NULL;
    int idx = find_local(env, name);
    return idx >= 0 ? &env->bindings[idx].value : NULL;
}

void env_assign(Environment* env, const char* name, Value value) {
    if (!env || !name) {
        value_destroy(&value);
        return;
    }
    for (Environment* current = env; current; current = current->parent) {
        int idx = find_local(current, name);
        if (idx >= 0) {
            value_destroy(&current->bindings[idx].value);
            current->bindings[idx].value = value;
            return;
        }
    }
    env_define(env, name, value);
}
