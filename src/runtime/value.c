// value.c - Runtime value representation for RHelix

#include "value.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "environment.h"

// === Constructors ===

Value value_none(void) {
    Value v;
    v.kind = VAL_NONE;
    return v;
}

Value value_bool(bool b) {
    Value v;
    v.kind = VAL_BOOL;
    v.as.b = b;
    return v;
}

Value value_int(long long i) {
    Value v;
    v.kind = VAL_INT;
    v.as.i = i;
    return v;
}

Value value_float(double f) {
    Value v;
    v.kind = VAL_FLOAT;
    v.as.f = f;
    return v;
}

Value value_string(const char* chars) {
    Value v;
    v.kind = VAL_STRING;
    if (chars) {
        v.as.string.length = (int)strlen(chars);
        v.as.string.chars = (char*)malloc(v.as.string.length + 1);
        if (v.as.string.chars) {
            memcpy(v.as.string.chars, chars, v.as.string.length + 1);
        }
    } else {
        v.as.string.chars = NULL;
        v.as.string.length = 0;
    }
    return v;
}
Value value_function(FunctionValue* fn) {
    Value v;
    v.kind = VAL_FUNCTION;
    v.as.function = fn;
    return v;
}

Value value_native(NativeFunction* fn) {
    Value v;
    v.kind = VAL_NATIVE;
    v.as.native = fn;
    return v;
}

Value value_range(long long start, long long stop, long long step) {
    Value v;
    v.kind = VAL_RANGE;
    RangeValue* r = (RangeValue*)malloc(sizeof(RangeValue));
    if (!r) {
        v.kind = VAL_NONE;
        return v;
    }
    r->start = start;
    r->stop = stop;
    r->step = step;
    r->current = start;
    v.as.range = r;
    return v;
}

Value value_list(void) {
    Value v;
    v.kind = VAL_LIST;
    ListValue* l = (ListValue*)malloc(sizeof(ListValue));
    if (!l) {
        v.kind = VAL_NONE;
        return v;
    }
    l->items = NULL;
    l->count = 0;
    l->capacity = 0;
    l->refcount = 1;
    v.as.list = l;
    return v;
}

// Append takes ownership of the element Value. The caller must NOT
// destroy it afterward; destroying the list destroys the element.
void list_append(ListValue* list, Value element) {
    if (!list) {
        value_destroy(&element);
        return;
    }
    if (list->count >= list->capacity) {
        int new_cap = list->capacity == 0 ? 8 : list->capacity * 2;
        Value* grown = (Value*)realloc(list->items, sizeof(Value) * new_cap);
        if (!grown) {
            value_destroy(&element);
            return;
        }
        list->items = grown;
        list->capacity = new_cap;
    }
    list->items[list->count++] = element;
}

Value value_class(const char* name, Environment* attrs) {
    Value v;
    ClassValue* c = (ClassValue*)malloc(sizeof(ClassValue));
    if (!c) {
        env_destroy(attrs);
        v.kind = VAL_NONE;
        return v;
    }
    c->name = strdup(name ? name : "<class>");
    c->attrs = attrs;
    c->refcount = 1;
    v.kind = VAL_CLASS;
    v.as.klass = c;
    return v;
}

Value value_instance(ClassValue* klass) {
    Value v;
    v.kind = VAL_NONE;
    if (!klass) return v;

    InstanceValue* inst = (InstanceValue*)malloc(sizeof(InstanceValue));
    if (!inst) return v;
    inst->fields = env_create(NULL);  // No parent: fields only
    if (!inst->fields) {
        free(inst);
        return v;
    }
    inst->klass = klass;
    klass->refcount++;                // The instance keeps its class alive
    inst->refcount = 1;

    v.kind = VAL_INSTANCE;
    v.as.instance = inst;
    return v;
}
// === Destructor ===
// Drops one reference to a class; frees it when the last one goes.
static void class_release(ClassValue* c) {
    if (c && --c->refcount == 0) {
        env_destroy(c->attrs);
        free(c->name);
        free(c);
    }
}
void value_destroy(Value* value) {
    if (!value) return;
    switch (value->kind) {
        case VAL_STRING:
            free(value->as.string.chars);
            value->as.string.chars = NULL;
            value->as.string.length = 0;
            break;
        case VAL_FUNCTION: {
            FunctionValue* fn = value->as.function;
            value->as.function = NULL;
            if (fn && --fn->refcount == 0) {
                env_destroy(fn->closure);  // Release our hold on the closure
                free(fn->name);
                free(fn);
            }
            break;
        }
        case VAL_NATIVE:
            // Native functions are immortal (static records); nothing to free.
            break;
        case VAL_RANGE:
            free(value->as.range);
            value->as.range = NULL;
            break;
        case VAL_LIST:
            if (value->as.list) {
                ListValue* l = value->as.list;
                value->as.list = NULL;
                if (--l->refcount > 0) break;   // Still shared elsewhere
                for (int i = 0; i < l->count; i++) {
                    value_destroy(&l->items[i]);
                }
                free(l->items);
                free(l);
            }
            break;
        case VAL_CLASS: {
            ClassValue* c = value->as.klass;
            value->as.klass = NULL;
            class_release(c);
            break;
        }
        case VAL_INSTANCE: {
            InstanceValue* inst = value->as.instance;
            value->as.instance = NULL;
            if (inst && --inst->refcount == 0) {
                env_destroy(inst->fields);
                class_release(inst->klass);
                free(inst);
            }
            break;
        }
        default:
            // Primitives own nothing on the heap.
            break;
    }
}

// === Debug ===

char* value_to_string(Value value) {
    // Buffer sized generously - snprintf caps at buffer size.
    char buf[128];
    switch (value.kind) {
        case VAL_NONE:
            return strdup("None");
        case VAL_BOOL:
            return strdup(value.as.b ? "true" : "false");
        case VAL_INT:
            snprintf(buf, sizeof(buf), "%lld", value.as.i);
            return strdup(buf);
        case VAL_FLOAT:
            // %g avoids trailing zeros while preserving precision
            snprintf(buf, sizeof(buf), "%g", value.as.f);
            return strdup(buf);
        case VAL_STRING: {
            // Wrap in quotes for debug output. Allocate length + 3 for the
            // two quotes and the null terminator.
            int len = value.as.string.length;
            char* result = (char*)malloc(len + 3);
            if (!result) return strdup("<oom>");
            result[0] = '"';
            if (value.as.string.chars) {
                memcpy(result + 1, value.as.string.chars, len);
            }
            result[len + 1] = '"';
            result[len + 2] = '\0';
            return result;
        }

      case VAL_FUNCTION: {
          char buf[128];
          snprintf(buf, sizeof(buf), "<function %s>",
              value.as.function && value.as.function->name
                  ? value.as.function->name : "?");
          return strdup(buf);
        }
      case VAL_NATIVE: {
          char buf[128];
          snprintf(buf, sizeof(buf), "<native function %s>",
            value.as.native && value.as.native->name
              ? value.as.native->name : "?");
          return strdup(buf);
}
      case VAL_RANGE: {
          char buf[128];
          if (value.as.range) {
              snprintf(buf, sizeof(buf), "range(%lld, %lld, %lld)",
                  value.as.range->start,
                  value.as.range->stop,
                  value.as.range->step);
          } else {
              snprintf(buf, sizeof(buf), "range(?)");
          }
          return strdup(buf);
      }
      case VAL_LIST: {
    if (!value.as.list || value.as.list->count == 0) {
        return strdup("[]");
    }
    size_t cap = 64;
    size_t len = 0;
    char* buf = (char*)malloc(cap);
    if (!buf) return strdup("[?]");
    buf[len++] = '[';
    for (int i = 0; i < value.as.list->count; i++) {
        if (i > 0) {
            if (len + 2 >= cap) {
                cap *= 2;
                buf = (char*)realloc(buf, cap);
                if (!buf) return strdup("[?]");
            }
            buf[len++] = ',';
            buf[len++] = ' ';
        }
        char* elem = value_to_string(value.as.list->items[i]);
        if (elem) {
            size_t elem_len = strlen(elem);
            while (len + elem_len + 2 >= cap) {
                cap *= 2;
                buf = (char*)realloc(buf, cap);
                if (!buf) {
                    free(elem);
                    return strdup("[?]");
                }
            }
            memcpy(buf + len, elem, elem_len);
            len += elem_len;
            free(elem);
        }
    }
    if (len + 2 >= cap) {
        cap += 2;
        buf = (char*)realloc(buf, cap);
        if (!buf) return strdup("[?]");
    }
    buf[len++] = ']';
    buf[len] = '\0';
    return buf;
}
      case VAL_CLASS:
          snprintf(buf, sizeof(buf), "<class %s>",
                   value.as.klass ? value.as.klass->name : "?");
          return strdup(buf);
      case VAL_INSTANCE:
          snprintf(buf, sizeof(buf), "<%s object>",
                   value.as.instance && value.as.instance->klass
                       ? value.as.instance->klass->name : "?");
          return strdup(buf);
        default:
            return strdup("<unknown>");
    }
}

// value_to_display: like value_to_string but strings are unquoted.
// Used by print() and other user-facing output. Caller must free.
char* value_to_display(Value value) {
    if (value.kind == VAL_STRING) {
        if (value.as.string.chars) {
            return strdup(value.as.string.chars);
        }
        return strdup("");
    }
    return value_to_string(value);
}

// === Equality ===

bool value_equals(Value a, Value b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
        case VAL_NONE:
            return true;
        case VAL_BOOL:
            return a.as.b == b.as.b;
        case VAL_INT:
            return a.as.i == b.as.i;
        case VAL_FLOAT:
            return a.as.f == b.as.f;
        case VAL_STRING:
            if (a.as.string.length != b.as.string.length) return false;
            if (!a.as.string.chars || !b.as.string.chars) {
                return a.as.string.chars == b.as.string.chars;
            }
            return memcmp(a.as.string.chars, b.as.string.chars,
                          a.as.string.length) == 0;
        case VAL_FUNCTION:
          // Function equality is identity - same FunctionValue pointer
          return a.as.function == b.as.function;
        case VAL_NATIVE:
          return a.as.native == b.as.native;
        case VAL_RANGE:
            if (!a.as.range || !b.as.range) return a.as.range == b.as.range;
            return a.as.range->start == b.as.range->start
                && a.as.range->stop == b.as.range->stop
                && a.as.range->step == b.as.range->step;
      case VAL_LIST:
      // Identity comparison - same ListValue pointer.
      // Structural equality can be added later if needed.
      return a.as.list == b.as.list;
    case VAL_CLASS:
      return a.as.klass == b.as.klass;
    case VAL_INSTANCE:
      return a.as.instance == b.as.instance;
    default:
        return false;
    }
}

// === Clone ===
Value value_clone(Value source) {
    switch (source.kind) {
      case VAL_NONE:
      case VAL_BOOL:
      case VAL_INT:
      case VAL_FLOAT:
      case VAL_NATIVE:
        // Nothing owned (natives are immortal): struct copy is enough
        return source;
      case VAL_FUNCTION:
        // Functions are shared: bump the refcount
        if (source.as.function) source.as.function->refcount++;
        return source;
        case VAL_STRING: {
            // Duplicate the char buffer for independent ownership.
            Value copy;
            copy.kind = VAL_STRING;
            copy.as.string.length = source.as.string.length;
            if (source.as.string.chars && source.as.string.length > 0) {
                copy.as.string.chars = (char*)malloc(source.as.string.length + 1);
                if (copy.as.string.chars) {
                    memcpy(copy.as.string.chars,
                           source.as.string.chars,
                           source.as.string.length + 1);
                } else {
                    copy.as.string.length = 0;
                }
            } else {
                copy.as.string.chars = NULL;
            }
            return copy;
        }
        case VAL_RANGE: {
            Value copy;
            copy.kind = VAL_RANGE;
            RangeValue* r = (RangeValue*)malloc(sizeof(RangeValue));
            if (!r) {
                copy.kind = VAL_NONE;
                return copy;
            }
            if (source.as.range) {
                *r = *source.as.range;
            } else {
                r->start = r->stop = r->step = r->current = 0;
            }
            copy.as.range = r;
            return copy;
        }
        case VAL_LIST:
            // Lists are shared, not copied: bump the refcount and return
            // the same ListValue. This gives Python's reference semantics.
            if (source.as.list) source.as.list->refcount++;
            return source;
        case VAL_CLASS:
          if (source.as.klass) source.as.klass->refcount++;
          return source;
        case VAL_INSTANCE:
          if (source.as.instance) source.as.instance->refcount++;
          return source;
        default:
            // Unknown kinds return None (safe fallback).
            return value_none();
    }
}
