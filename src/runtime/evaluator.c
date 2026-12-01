// evaluator.c - Tree-walking interpreter for RHelix expressions

#include "evaluator.h"
#include "../compiler/token.h"
#include "../compiler/ast.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

// === Helpers ===

static Value runtime_error(ASTNode* node, const char* format, ...) {
    fprintf(stderr, "[runtime] line %d, col %d: ",
            node ? node->line : 0,
            node ? node->column : 0);
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fprintf(stderr, "\n");
    return value_none();
}

static bool is_numeric(Value v) {
    return v.kind == VAL_INT || v.kind == VAL_FLOAT;
}

static double to_double(Value v) {
    return v.kind == VAL_INT ? (double)v.as.i : v.as.f;
}

static bool is_truthy(Value v) {
    switch (v.kind) {
        case VAL_NONE:   return false;
        case VAL_BOOL:   return v.as.b;
        case VAL_INT:    return v.as.i != 0;
        case VAL_FLOAT:  return v.as.f != 0.0;
        case VAL_STRING: return v.as.string.length > 0;
        case VAL_FUNCTION: return v.as.function != NULL;
        case VAL_NATIVE: return v.as.native != NULL;
        case VAL_RANGE: return v.as.range != NULL;
        case VAL_LIST: return v.as.list != NULL && v.as.list->count > 0;
        default:         return true;
    }
}

// Shorthand for building a StmtResult with SIGNAL_NORMAL.
static StmtResult stmt_ok(Value v) {
    StmtResult r;
    r.value = v;
    r.signal = SIGNAL_NORMAL;
    return r;
}

// Shorthand for building a StmtResult with SIGNAL_RETURN.
static StmtResult stmt_return(Value v) {
    StmtResult r;
    r.value = v;
    r.signal = SIGNAL_RETURN;
    return r;
}

// Shorthand for SIGNAL_BREAK - carries a None value since break
// doesn't produce a value.
static StmtResult stmt_break(void) {
    StmtResult r;
    r.value = value_none();
    r.signal = SIGNAL_BREAK;
    return r;
}

// Shorthand for SIGNAL_CONTINUE - same value semantics as break.
static StmtResult stmt_continue(void) {
    StmtResult r;
    r.value = value_none();
    r.signal = SIGNAL_CONTINUE;
    return r;
}

// === Binary arithmetic ===

static Value eval_arithmetic(ASTNode* node, TokenType op, Value left, Value right) {

    if (left.kind == VAL_STRING && right.kind == VAL_STRING) {
        if (op == TOKEN_PLUS) {
            int total = left.as.string.length + right.as.string.length;
            char* buf = (char*)malloc(total + 1);
            if (!buf) return value_none();
            memcpy(buf, left.as.string.chars, left.as.string.length);
            memcpy(buf + left.as.string.length,
                   right.as.string.chars, right.as.string.length);
            buf[total] = '\0';
            Value result;
            result.kind = VAL_STRING;
            result.as.string.chars = buf;
            result.as.string.length = total;
            return result;
        }
        return runtime_error(node, "unsupported string operation");
    }

    if (!is_numeric(left) || !is_numeric(right)) {
        return runtime_error(node,
            "cannot apply arithmetic to non-numeric values");
    }

    bool promote = (left.kind == VAL_FLOAT || right.kind == VAL_FLOAT);

    if (promote) {
        double l = to_double(left);
        double r = to_double(right);
        switch (op) {
            case TOKEN_PLUS:    return value_float(l + r);
            case TOKEN_MINUS:   return value_float(l - r);
            case TOKEN_STAR:    return value_float(l * r);
            case TOKEN_SLASH:
                if (r == 0.0) return runtime_error(node, "division by zero");
                return value_float(l / r);
            case TOKEN_PERCENT:
                if (r == 0.0) return runtime_error(node, "modulo by zero");
                return value_float(l - r * ((long long)(l / r)));
            default: return runtime_error(node, "unsupported arithmetic op");
        }
    }

    long long l = left.as.i;
    long long r = right.as.i;
    switch (op) {
        case TOKEN_PLUS:    return value_int(l + r);
        case TOKEN_MINUS:   return value_int(l - r);
        case TOKEN_STAR:    return value_int(l * r);
        case TOKEN_SLASH:
            if (r == 0) return runtime_error(node, "division by zero");
            return value_int(l / r);
        case TOKEN_PERCENT:
            if (r == 0) return runtime_error(node, "modulo by zero");
            return value_int(l % r);
        default: return runtime_error(node, "unsupported arithmetic op");
    }
}

// === Binary comparison ===

static Value eval_comparison(ASTNode* node, Value left, Value right) {
    TokenType op = node->as.binary.op;

    if (is_numeric(left) && is_numeric(right)) {
        double l = to_double(left);
        double r = to_double(right);
        switch (op) {
            case TOKEN_LESS:            return value_bool(l < r);
            case TOKEN_GREATER:         return value_bool(l > r);
            case TOKEN_LESS_EQUALS:     return value_bool(l <= r);
            case TOKEN_GREATER_EQUALS:  return value_bool(l >= r);
            case TOKEN_EQUALS_EQUALS:   return value_bool(l == r);
            case TOKEN_NOT_EQUALS:      return value_bool(l != r);
            default: return runtime_error(node, "unsupported comparison op");
        }
    }

    if (left.kind == VAL_STRING && right.kind == VAL_STRING) {
        if (op == TOKEN_EQUALS_EQUALS) return value_bool(value_equals(left, right));
        if (op == TOKEN_NOT_EQUALS)    return value_bool(!value_equals(left, right));
        return runtime_error(node, "cannot order strings with <, >, <=, >=");
    }

    if (op == TOKEN_EQUALS_EQUALS) return value_bool(value_equals(left, right));
    if (op == TOKEN_NOT_EQUALS)    return value_bool(!value_equals(left, right));

    return runtime_error(node, "cannot compare values of incompatible types");
}

// === Binary logical (short-circuit) ===

static Value eval_logical(ASTNode* node, Environment* env) {
    TokenType op = node->as.binary.op;
    Value left = evaluate(node->as.binary.left, env);

    if (op == TOKEN_AND) {
        if (!is_truthy(left)) return left;
        value_destroy(&left);
        return evaluate(node->as.binary.right, env);
    }
    if (op == TOKEN_OR) {
        if (is_truthy(left)) return left;
        value_destroy(&left);
        return evaluate(node->as.binary.right, env);
    }
    value_destroy(&left);
    return runtime_error(node, "unsupported logical op");
}

// === Unary ===

static Value eval_unary(ASTNode* node, Environment* env) {
    TokenType op = node->as.unary.op;
    Value operand = evaluate(node->as.unary.operand, env);

    if (op == TOKEN_NOT) {
        bool result = !is_truthy(operand);
        value_destroy(&operand);
        return value_bool(result);
    }

    if (op == TOKEN_MINUS) {
        if (operand.kind == VAL_INT) {
            Value r = value_int(-operand.as.i);
            value_destroy(&operand);
            return r;
        }
        if (operand.kind == VAL_FLOAT) {
            Value r = value_float(-operand.as.f);
            value_destroy(&operand);
            return r;
        }
        value_destroy(&operand);
        return runtime_error(node, "unary '-' requires numeric operand");
    }

    if (op == TOKEN_PLUS) {
        if (is_numeric(operand)) return operand;
        value_destroy(&operand);
        return runtime_error(node, "unary '+' requires numeric operand");
    }

    value_destroy(&operand);
    return runtime_error(node, "unsupported unary op");
}
// === Classes, instances, and attributes ===

// Reads attribute `name` from an already-evaluated object. Instance
// fields win; otherwise falls back to the class (methods, class variables).
// Does not consume obj. Returns an owned Value.
static Value get_attribute(ASTNode* node, Value obj) {
    const char* name = node->as.attribute.name;

    if (obj.kind == VAL_INSTANCE && obj.as.instance) {
        InstanceValue* inst = obj.as.instance;
        Value* field = env_get_local(inst->fields, name);
        if (field) return value_clone(*field);
        Value* cls_attr = env_get_local(inst->klass->attrs, name);
        if (cls_attr) return value_clone(*cls_attr);
        return runtime_error(node, "'%s' object has no attribute '%s'",
                             inst->klass->name, name);
    }
    if (obj.kind == VAL_CLASS && obj.as.klass) {
        Value* attr = env_get_local(obj.as.klass->attrs, name);
        if (attr) return value_clone(*attr);
        return runtime_error(node, "class '%s' has no attribute '%s'",
                             obj.as.klass->name, name);
    }
    return runtime_error(node, "value has no attribute '%s'", name);
}

// Evaluates obj.name
static Value eval_attribute(ASTNode* node, Environment* env) {
    Value obj = evaluate(node->as.attribute.object, env);
    Value result = get_attribute(node, obj);
    value_destroy(&obj);
    return result;
}

// The table an object stores its attributes in, or NULL if it has none.
static Environment* attr_table(Value v) {
    if (v.kind == VAL_INSTANCE && v.as.instance) return v.as.instance->fields;
    if (v.kind == VAL_CLASS && v.as.klass) return v.as.klass->attrs;
    return NULL;
}

// True if v is the only reference to its object, meaning the object
// disappears as soon as v is released (e.g., the temporary in Point().x).
static bool holds_only_reference(Value v) {
    if (v.kind == VAL_INSTANCE && v.as.instance) return v.as.instance->refcount == 1;
    if (v.kind == VAL_CLASS && v.as.klass) return v.as.klass->refcount == 1;
    return false;
}

// Calls a user-defined function. When self is non-NULL (a method call),
// it is bound to the first parameter and the call's arguments fill the
// rest. Arguments are evaluated in the caller's environment.
static Value invoke_function(ASTNode* node, FunctionValue* fn, Value* self,
                             Environment* env) {
    ASTNode* def = fn->definition;
    const char* fname = fn->name ? fn->name : "<anonymous>";
    int offset = self ? 1 : 0;
    int params = def->as.function_def.param_count;
    int given = node->as.call.arg_count;

    if (self && params < 1) {
        return runtime_error(node,
            "method %s() must take 'self' as its first parameter", fname);
    }
    if (params - offset != given) {
        return runtime_error(node,
            "%s() takes %d arguments but %d were given",
            fname, params - offset, given);
    }

    Environment* call_env = env_create(fn->closure);
    if (!call_env) {
        return runtime_error(node, "could not create call environment");
    }

    if (self) {
        env_define(call_env, def->as.function_def.params[0].name,
                   value_clone(*self));
    }
    for (int i = 0; i < given; i++) {
        Value arg_val = evaluate(node->as.call.args[i], env);
        env_define(call_env, def->as.function_def.params[i + offset].name,
                   arg_val);
    }

    StmtResult body_result = evaluate_statement(def->as.function_def.body, call_env);
    Value return_value;
    if (body_result.signal == SIGNAL_RETURN) {
        return_value = body_result.value;
    } else {
        value_destroy(&body_result.value);
        return_value = value_none();
    }

    env_destroy(call_env);  // Releases the scope (kept alive if a closure captured it)
    return return_value;
}

// Calling a class: Point(3, 4) creates an instance, then runs __init__
// (if the class defines one) with the new instance as self.
static Value instantiate(ASTNode* node, ClassValue* klass, Environment* env) {
    Value inst = value_instance(klass);
    if (inst.kind != VAL_INSTANCE) {
        return runtime_error(node, "could not allocate instance");
    }

    Value* init = env_get_local(klass->attrs, "__init__");
    if (init && init->kind == VAL_FUNCTION && init->as.function) {
        Value init_ref = value_clone(*init);
        Value result = invoke_function(node, init_ref.as.function, &inst, env);
        value_destroy(&result);  // __init__'s return value is ignored
        value_destroy(&init_ref);
    } else if (node->as.call.arg_count > 0) {
        value_destroy(&inst);
        return runtime_error(node,
            "%s() takes no arguments (define __init__ to accept them)",
            klass->name);
    }
    return inst;
}
// === Function calls ===
// Evaluates a call: extracts the callable, evaluates arguments,
// creates a child environment with parameters bound, executes the
// body, unwinds on return.

static Value eval_call(ASTNode* node, Environment* env) {
    ASTNode* callee_node = node->as.call.callee;
    Value callee;

    // obj.method(args): if obj is an instance and the name is a method
    // on its class, call it with obj bound to the first parameter (self).
    if (callee_node->type == AST_ATTRIBUTE) {
        Value obj = evaluate(callee_node->as.attribute.object, env);
        if (obj.kind == VAL_INSTANCE && obj.as.instance) {
            InstanceValue* inst = obj.as.instance;
            const char* name = callee_node->as.attribute.name;
            // An instance field with the same name hides the method (Python rule)
            Value* method = env_get_local(inst->fields, name)
                ? NULL
                : env_get_local(inst->klass->attrs, name);
            if (method && method->kind == VAL_FUNCTION && method->as.function) {
                Value fn_ref = value_clone(*method);  // Keep the method alive during the call
                Value result = invoke_function(node, fn_ref.as.function, &obj, env);
                value_destroy(&fn_ref);
                value_destroy(&obj);
                return result;
            }
        }
        // Not a method call: read the attribute from the object we already have
        callee = get_attribute(callee_node, obj);
        value_destroy(&obj);
    } else {
        callee = evaluate(callee_node, env);
    }

    // Native (C) function
    if (callee.kind == VAL_NATIVE) {
        NativeFunction* nfn = callee.as.native;
        if (!nfn) {
            value_destroy(&callee);
            return runtime_error(node, "value is not callable");
        }

        int actual = node->as.call.arg_count;
        if (nfn->arity != -1 && nfn->arity != actual) {
            value_destroy(&callee);
            return runtime_error(node,
                "%s() takes %d arguments but %d were given",
                nfn->name ? nfn->name : "<native>", nfn->arity, actual);
        }

        Value* args = (Value*)malloc(sizeof(Value) * (actual > 0 ? actual : 1));
        for (int i = 0; i < actual; i++) {
            args[i] = evaluate(node->as.call.args[i], env);
        }

        Value result = nfn->fn(actual, args);

        for (int i = 0; i < actual; i++) {
            value_destroy(&args[i]);
        }
        free(args);
        value_destroy(&callee);
        return result;
    }

    // Calling a class creates an instance
    if (callee.kind == VAL_CLASS && callee.as.klass) {
        Value result = instantiate(node, callee.as.klass, env);
        value_destroy(&callee);
        return result;
    }

    if (callee.kind != VAL_FUNCTION || !callee.as.function) {
        value_destroy(&callee);
        return runtime_error(node, "value is not callable");
    }

    // Plain user-defined function
    Value result = invoke_function(node, callee.as.function, NULL, env);
    value_destroy(&callee);
    return result;
}

// === Subscripts (indexing) ===

// Converts a possibly-negative index into a valid array position.
// Python semantics: -1 is the last element. Reports an error and
// returns false if the index is out of range.
static bool normalize_index(ASTNode* node, long long raw, int count, int* out) {
    long long idx = raw < 0 ? raw + count : raw;
    if (idx < 0 || idx >= count) {
        runtime_error(node, "index %lld out of range for length %d", raw, count);
        return false;
    }
    *out = (int)idx;
    return true;
}

// Reads xs[i] for lists and strings.
static Value eval_subscript(ASTNode* node, Environment* env) {
    // Evaluate the index first, before borrowing any pointers into storage
    Value index = evaluate(node->as.subscript.index, env);
    if (index.kind != VAL_INT) {
        value_destroy(&index);
        return runtime_error(node, "indices must be integers");
    }
    long long raw = index.as.i;
    value_destroy(&index);

    // Borrow the container when it's a plain variable, so reading one
    // element doesn't deep-copy the whole list. Otherwise evaluate it.
    Value owned = value_none();
    Value* container;
    ASTNode* object = node->as.subscript.object;
    if (object->type == AST_IDENTIFIER) {
        container = env_get(env, object->as.identifier.name);
        if (!container) {
            return runtime_error(object, "undefined variable '%s'",
                                 object->as.identifier.name);
        }
    } else {
        owned = evaluate(object, env);
        container = &owned;
    }

    Value result;
    int idx;
    if (container->kind == VAL_LIST && container->as.list) {
        if (normalize_index(node, raw, container->as.list->count, &idx)) {
            result = value_clone(container->as.list->items[idx]);
        } else {
            result = value_none();
        }
    } else if (container->kind == VAL_STRING) {
        if (normalize_index(node, raw, container->as.string.length, &idx)) {
            char buf[2] = { container->as.string.chars[idx], '\0' };
            result = value_string(buf);
        } else {
            result = value_none();
        }
    } else {
        result = runtime_error(node,
            "value is not subscriptable (only lists and strings support [])");
    }

    value_destroy(&owned);  // No-op when we borrowed
    return result;
}

// Resolves an assignment target to a pointer into live storage.
// Identifiers resolve to their env slot; xs[i] resolves to the list
// slot. Works recursively, so grid[0][1] = x works too.
// Returns NULL (after reporting an error) if the target isn't assignable.
static Value* resolve_place(ASTNode* node, Environment* env) {
    if (node->type == AST_IDENTIFIER) {
        Value* stored = env_get(env, node->as.identifier.name);
        if (!stored) {
            runtime_error(node, "undefined variable '%s'",
                          node->as.identifier.name);
            return NULL;
        }
        return stored;
    }

    if (node->type == AST_SUBSCRIPT) {
        // Evaluate the index BEFORE taking pointers, so nothing the
        // index expression does can move memory under us.
        Value index = evaluate(node->as.subscript.index, env);
        if (index.kind != VAL_INT) {
            value_destroy(&index);
            runtime_error(node, "indices must be integers");
            return NULL;
        }
        long long raw = index.as.i;
        value_destroy(&index);

        Value* container = resolve_place(node->as.subscript.object, env);
        if (!container) return NULL;

        if (container->kind == VAL_STRING) {
            runtime_error(node, "strings are immutable; cannot assign to an index");
            return NULL;
        }
        if (container->kind != VAL_LIST || !container->as.list) {
            runtime_error(node, "only lists support index assignment");
            return NULL;
        }

        int idx;
        if (!normalize_index(node, raw, container->as.list->count, &idx)) {
            return NULL;
        }
        return &container->as.list->items[idx];
    }
    if (node->type == AST_ATTRIBUTE) {
    const char* name = node->as.attribute.name;
    Value obj = evaluate(node->as.attribute.object, env);
    Environment* table = attr_table(obj);
    if (!table) {
        value_destroy(&obj);
        runtime_error(node, "value has no attribute '%s'", name);
        return NULL;
    }
    // If nothing else holds this object (e.g. Point().x += 1), its
    // storage vanishes when we release it, so there's no place to write.
    if (holds_only_reference(obj)) {
        value_destroy(&obj);
        runtime_error(node, "cannot modify an attribute of a temporary value");
        return NULL;
    }

    Value* slot = env_get_local(table, name);
    // Python rule: p.count += 1 reads the class's value when the
    // instance has none, then writes the result onto the instance.
    if (!slot && obj.kind == VAL_INSTANCE) {
        Value* cls_attr = env_get_local(obj.as.instance->klass->attrs, name);
        if (cls_attr) {
            env_define(table, name, value_clone(*cls_attr));
            slot = env_get_local(table, name);
        }
    }
    value_destroy(&obj);  // Object stays alive: something else holds it
    if (!slot) {
        runtime_error(node, "no attribute '%s' to update", name);
        return NULL;
    }
    return slot;
}

    runtime_error(node, "cannot assign to this expression");
    return NULL;
}

// === Main expression dispatch ===

Value evaluate(ASTNode* node, Environment* env) {
    if (!node) return value_none();

    switch (node->type) {
        // === Literals ===
        case AST_LITERAL_INT:
            return value_int(node->as.literal_int.value);
        case AST_LITERAL_FLOAT:
            return value_float(node->as.literal_float.value);
        case AST_LITERAL_STRING:
            return value_string(node->as.literal_string.value);
        case AST_LITERAL_BOOL:
            return value_bool(node->as.literal_bool.value);
        case AST_LITERAL_NONE:
            return value_none();

        // === Identifier (variable lookup) ===
        case AST_IDENTIFIER: {
            Value* stored = env_get(env, node->as.identifier.name);
            if (!stored) {
                return runtime_error(node,
                    "undefined variable '%s'",
                    node->as.identifier.name);
            }
            return value_clone(*stored);
        }

        // === Grouping ===
        case AST_GROUPING:
            return evaluate(node->as.grouping.expression, env);

        // === Binary ===
        case AST_BINARY: {
            TokenType op = node->as.binary.op;

            if (op == TOKEN_AND || op == TOKEN_OR) {
                return eval_logical(node, env);
            }

            Value left = evaluate(node->as.binary.left, env);
            Value right = evaluate(node->as.binary.right, env);
            Value result;

            if (op == TOKEN_LESS || op == TOKEN_GREATER ||
                op == TOKEN_LESS_EQUALS || op == TOKEN_GREATER_EQUALS ||
                op == TOKEN_EQUALS_EQUALS || op == TOKEN_NOT_EQUALS) {
                result = eval_comparison(node, left, right);
            }
            else if (op == TOKEN_PLUS || op == TOKEN_MINUS ||
                     op == TOKEN_STAR || op == TOKEN_SLASH ||
                     op == TOKEN_PERCENT) {
                result = eval_arithmetic(node, op, left, right);
            }
            else {
                result = runtime_error(node, "unsupported binary operator");
            }

            value_destroy(&left);
            value_destroy(&right);
            return result;
        }

        // === Unary ===
        case AST_UNARY:
            return eval_unary(node, env);

        // === Ternary (x if cond else y) ===
        case AST_TERNARY: {
            Value cond = evaluate(node->as.ternary.condition, env);
            bool truthy = is_truthy(cond);
            value_destroy(&cond);
            return truthy
                ? evaluate(node->as.ternary.then_expr, env)
                : evaluate(node->as.ternary.else_expr, env);
        }

        // === Function call ===
        case AST_CALL:
            return eval_call(node, env);

        // === Deferred to future sessions ===
        case AST_ATTRIBUTE:
            return eval_attribute(node, env);
        case AST_SUBSCRIPT:
            return eval_subscript(node, env);
      case AST_LIST_LITERAL: {
          Value list_val = value_list();
          if (list_val.kind != VAL_LIST) {
              return runtime_error(node, "could not allocate list");
          }
          // Evaluate each element and append (list takes ownership)
          for (int i = 0; i < node->as.list_literal.count; i++) {
              Value elem = evaluate(node->as.list_literal.elements[i], env);
              list_append(list_val.as.list, elem);
          }
          return list_val;
        }

        case AST_DICT_LITERAL:
          return runtime_error(node,
              "dict literals not yet supported");
        case AST_LAMBDA:
            return runtime_error(node, "lambdas not yet supported (Session 4+)");

        default:
            return runtime_error(node, "unsupported AST node type");
    }
}

// === Statement evaluation ===
//
// Returns StmtResult { value, returned }. If returned is true, a
// return statement fired and the value should propagate up. Callers
// (block iteration, function calls) check this flag and unwind.

StmtResult evaluate_statement(ASTNode* node, Environment* env) {
    if (!node) return stmt_ok(value_none());

    switch (node->type) {
        // === Expression statement ===
        case AST_EXPRESSION_STMT:
            return stmt_ok(evaluate(node->as.expression_stmt.expression, env));

        // === Assignment ===
        // Assigning to a bare name always binds in the CURRENT scope,
        // like Python: inside a function, `x = 2` creates a local and
        // never overwrites a global named x.
        case AST_ASSIGNMENT: {
            ASTNode* target = node->as.assignment.target;

            if (target->type == AST_IDENTIFIER) {
                Value rhs = evaluate(node->as.assignment.value, env);
                env_define(env, target->as.identifier.name, rhs);
                return stmt_ok(value_none());
            }

            if (target->type == AST_SUBSCRIPT) {
                // Python order: evaluate the right-hand side first
                Value rhs = evaluate(node->as.assignment.value, env);
                Value* slot = resolve_place(target, env);
                if (!slot) {
                    value_destroy(&rhs);
                    return stmt_ok(value_none());
                }
                value_destroy(slot);  // Free the old element
                *slot = rhs;          // List takes ownership of the new one
                return stmt_ok(value_none());
            }

            if (target->type == AST_ATTRIBUTE) {
    Value rhs = evaluate(node->as.assignment.value, env);
    Value obj = evaluate(target->as.attribute.object, env);
    Environment* table = attr_table(obj);
    if (!table) {
        value_destroy(&rhs);
        value_destroy(&obj);
        return stmt_ok(runtime_error(node,
            "cannot set attribute '%s' on this value",
            target->as.attribute.name));
    }
    env_define(table, target->as.attribute.name, rhs);  // Takes ownership
    value_destroy(&obj);
    return stmt_ok(value_none());
}

return stmt_ok(runtime_error(node,
    "assignment target must be a name, subscript, or attribute"));
        }

        // === Augmented assignment (+=, -=, *=, /=, %=) ===
        case AST_AUGMENTED_ASSIGNMENT: {
            ASTNode* target = node->as.augmented_assignment.target;
            Value rhs = evaluate(node->as.augmented_assignment.value, env);

            Value* slot;
            if (target->type == AST_IDENTIFIER) {
                // `x += 1` assigns to x, so x must exist in this scope
                // (Python rule: a function can't += a global without `global`)
                slot = env_get_local(env, target->as.identifier.name);
                if (!slot) {
                    value_destroy(&rhs);
                    return stmt_ok(runtime_error(node,
                        "'%s' is not defined in this scope",
                        target->as.identifier.name));
                }
            } else {
                // xs[i] += v: xs itself is only read, so normal lookup applies
                slot = resolve_place(target, env);
                if (!slot) {
                    value_destroy(&rhs);
                    return stmt_ok(value_none());
                }
            }

            Value result = eval_arithmetic(node,
                                           node->as.augmented_assignment.op,
                                           *slot, rhs);
            value_destroy(&rhs);

            // Arithmetic never legitimately produces None, so None means
            // an error was reported. Keep the old value, like Python does.
            if (result.kind == VAL_NONE) {
                return stmt_ok(value_none());
            }

            value_destroy(slot);  // Free the old value
            *slot = result;       // Store the new one
            return stmt_ok(value_none());
        }

        // === If statement ===
        case AST_IF: {
            Value cond = evaluate(node->as.if_stmt.condition, env);
            bool truthy = is_truthy(cond);
            value_destroy(&cond);

            if (truthy) {
                if (node->as.if_stmt.then_block) {
                    return evaluate_statement(node->as.if_stmt.then_block, env);
                }
            } else if (node->as.if_stmt.else_block) {
                return evaluate_statement(node->as.if_stmt.else_block, env);
            }
            return stmt_ok(value_none());
        }

        // === Return statement ===
        case AST_RETURN: {
            Value ret_val = node->as.ret.value
                ? evaluate(node->as.ret.value, env)
                : value_none();
            return stmt_return(ret_val);
        }

        // === Function definition ===
        case AST_FUNCTION_DEF: {
            // Allocate a FunctionValue capturing the current env as closure
            FunctionValue* fn = (FunctionValue*)malloc(sizeof(FunctionValue));
            if (!fn) {
                return stmt_ok(runtime_error(node, "could not allocate function value"));
            }
            fn->definition = node;
            fn->closure = env;
            env_retain(env);   // The function keeps its defining scope alive
            fn->refcount = 1;  // Owned by the binding created below
            fn->name = node->as.function_def.name
                ? strdup(node->as.function_def.name)
                : strdup("<anonymous>");

            // Wrap in a Value and store in current environment under
            // the function's name.
            Value fn_val = value_function(fn);
            if (node->as.function_def.name) {
                env_define(env, node->as.function_def.name, fn_val);
            } else {
                // Anonymous - shouldn't happen for FUNCTION_DEF, but be safe
                value_destroy(&fn_val);
            }
            return stmt_ok(value_none());
        }

        // === Module: execute statements in order, propagate returns ===
        case AST_MODULE: {
            Value last = value_none();
            for (int i = 0; i < node->as.module.count; i++) {
                value_destroy(&last);
                StmtResult r = evaluate_statement(node->as.module.statements[i], env);
                if (r.signal == SIGNAL_RETURN) {
                    // Return escaping the module (shouldn't happen in normal code)
                    return r;
                }
                last = r.value;
            }
            return stmt_ok(last);
        }

        // === Block: execute statements in order, propagate returns ===
        case AST_BLOCK: {
            Value last = value_none();
            for (int i = 0; i < node->as.block.count; i++) {
                value_destroy(&last);
                StmtResult r = evaluate_statement(node->as.block.statements[i], env);
                if (r.signal != SIGNAL_NORMAL) {
                    return r;  // Propagate up to function call site
                }
                last = r.value;
            }
            return stmt_ok(last);
        }

        // === Pass ===
        case AST_PASS:
            return stmt_ok(value_none());

        case AST_BREAK:
          return stmt_break();

        case AST_CONTINUE:
          return stmt_continue();

        // === Deferred to future sessions ===
      case AST_WHILE: {
          // Loop until condition is falsy.
          // Body block's StmtResult signal tells us how to react:
          //   SIGNAL_BREAK    -> exit loop
          //   SIGNAL_CONTINUE -> skip to next iteration
          //   SIGNAL_RETURN   -> propagate up (enclosing function returns)
          //   SIGNAL_NORMAL   -> continue to next iteration
          while (1) {
              Value cond = evaluate(node->as.while_stmt.condition, env);
              bool truthy = is_truthy(cond);
              value_destroy(&cond);
              if (!truthy) break;

              if (node->as.while_stmt.body) {
                  StmtResult r = evaluate_statement(node->as.while_stmt.body, env);
                  if (r.signal == SIGNAL_BREAK) {
                      value_destroy(&r.value);
                      break;
                  }
                  if (r.signal == SIGNAL_RETURN) {
                      return r;  // Propagate up
                  }
                  // SIGNAL_CONTINUE and SIGNAL_NORMAL both proceed to
                  // next iteration; just clean up the value.
                  value_destroy(&r.value);
              }
          }
          return stmt_ok(value_none());
      }
      case AST_FOR: {
          // Evaluate the iterable
          Value iter = evaluate(node->as.for_stmt.iterable, env);

          // === VAL_RANGE path ===
          if (iter.kind == VAL_RANGE && iter.as.range) {
              RangeValue* r = iter.as.range;
              long long step = r->step;
              if (step == 0) {
                  value_destroy(&iter);
                  return stmt_ok(runtime_error(node,
                      "range step cannot be zero"));
              }

              long long current = r->start;
              while ((step > 0 && current < r->stop) ||
                     (step < 0 && current > r->stop)) {
                  env_define(env, node->as.for_stmt.var_name, value_int(current));

                  if (node->as.for_stmt.body) {
                      StmtResult body_result = evaluate_statement(node->as.for_stmt.body, env);
                      if (body_result.signal == SIGNAL_BREAK) {
                          value_destroy(&body_result.value);
                          break;
                      }
                      if (body_result.signal == SIGNAL_RETURN) {
                          value_destroy(&iter);
                          return body_result;
                      }
                      value_destroy(&body_result.value);
                  }
                  current += step;
              }
              value_destroy(&iter);
              return stmt_ok(value_none());
          }

          // === VAL_LIST path ===
          if (iter.kind == VAL_LIST && iter.as.list) {
              ListValue* l = iter.as.list;
              for (int i = 0; i < l->count; i++) {
                  // Bind loop variable to a clone so loop mutations don't
                  // corrupt the source list
                  env_define(env, node->as.for_stmt.var_name,
                             value_clone(l->items[i]));

                  if (node->as.for_stmt.body) {
                      StmtResult body_result = evaluate_statement(node->as.for_stmt.body, env);
                      if (body_result.signal == SIGNAL_BREAK) {
                          value_destroy(&body_result.value);
                          break;
                      }
                      if (body_result.signal == SIGNAL_RETURN) {
                          value_destroy(&iter);
                          return body_result;
                      }
                      value_destroy(&body_result.value);
                  }
              }
              value_destroy(&iter);
              return stmt_ok(value_none());
          }

          // Not iterable
          value_destroy(&iter);
          return stmt_ok(runtime_error(node,
              "for loop requires a range or list"));
      }
      case AST_CLASS_DEF: {
  if (node->as.class_def.base_count > 0) {
      return stmt_ok(runtime_error(node,
          "inheritance is not supported yet (class '%s')",
          node->as.class_def.name));
  }
  // Run the class body in its own scope. Every def and assignment
  // in the body lands there, and that scope becomes the class's
  // attribute table.
  Environment* attrs = env_create(env);
  if (!attrs) {
      return stmt_ok(runtime_error(node, "could not create class scope"));
  }
  StmtResult body = evaluate_statement(node->as.class_def.body, attrs);
  value_destroy(&body.value);

  Value cls = value_class(node->as.class_def.name, attrs);
  if (cls.kind != VAL_CLASS) {
      return stmt_ok(runtime_error(node, "could not allocate class"));
  }
  env_define(env, node->as.class_def.name, cls);
  return stmt_ok(value_none());
}

        default:
            // Bare expression as statement
            return stmt_ok(evaluate(node, env));
    }
}
