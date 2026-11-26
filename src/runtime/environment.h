// environment.h - Runtime environment (variable scope) for RHelix
//
// An Environment maps variable names to Values. Environments chain via
// parent pointers to form scope chains; lookup walks from the current
// scope up to global, and the first match wins (shadowing).
//
// Lifetime: Environments are reference counted. env_create returns an
// environment with refcount 1 and takes a reference on its parent.
// Functions take a reference on their closure environment. env_destroy
// RELEASES a reference; the environment is freed only when the last
// reference goes away. This is what lets a closure outlive the
// function call that created it.
//
// Known limitation: a function stored in the same scope it closes over
// forms a cycle (scope -> function -> scope) and is never freed. That's
// a leak, not a crash. A cycle collector can fix it later.
//
// Ownership:
// - Environment owns its name strings and its Value bindings
// - env_get / env_get_local return NON-OWNING pointers into storage

#ifndef RHELIX_ENVIRONMENT_H
#define RHELIX_ENVIRONMENT_H

#include "value.h"

typedef struct Binding {
    char* name;    // Owned; strdup'd on define
    Value value;   // Owned; destroyed when the environment is freed
} Binding;

typedef struct Environment {
    Binding* bindings;
    int count;
    int capacity;
    int refcount;                // References held on this scope
    struct Environment* parent;  // Owning reference; NULL for global
} Environment;

// === Lifecycle ===

// Create a scope with refcount 1. Takes a reference on parent (if any).
Environment* env_create(Environment* parent);

// Take an additional reference on an environment.
void env_retain(Environment* env);

// Release a reference. Frees the environment (and releases its parent)
// when the last reference is gone.
void env_destroy(Environment* env);

// === Operations ===

// Define or overwrite a binding in THIS scope.
void env_define(Environment* env, const char* name, Value value);

// Look up a name, walking the parent chain. Non-owning pointer or NULL.
Value* env_get(Environment* env, const char* name);

// Look up a name in THIS scope only. Non-owning pointer or NULL.
Value* env_get_local(Environment* env, const char* name);

// Update an existing binding anywhere in the chain, or define locally.
// (No longer used by the evaluator for plain assignment; kept for
// future `global`/`nonlocal` support.)
void env_assign(Environment* env, const char* name, Value value);

#endif // RHELIX_ENVIRONMENT_H
