# RHelix

A custom programming language with Python-like syntax and explicit performance
primitives, implemented in C. A learning project following the architecture
laid out in *Crafting Interpreters*.

## What is RHelix

RHelix is a Python-syntax language with first-class memory and parallelism
annotations. The design goal is to keep the readability and indentation-based
structure of Python while letting the programmer make explicit decisions about
allocation, ownership, and parallel execution where those decisions matter.

- **Familiar surface syntax** — indentation-significant blocks, `def`, `class`,
  `if/else`, `while`, `for ... in`, type annotations
- **Explicit performance primitives** — `@arena`, `@parallel`, stack-allocation
  hints, and a `with` block form for scoped memory regions
- **C runtime** — reference counting with cycle detection, written from scratch
- **Single-pass recursive descent compiler frontend** — no parser generators,
  no external dependencies

This is a learning project, public for documentation and reference. It is not
production-ready and is not intended to be.

## Current Status

The compiler frontend is substantially complete. RHelix source code with
function declarations, type annotations, control flow, data access, classes
with inheritance, decorators, loop control, and boolean logic parses into a
well-formed AST. The frontend is feature-complete relative to the original scope. Semantic analysis is under construction — scope tracking, symbol tables, and name resolution are working. Code generation is not yet implemented.

The repo can parse this without complaint:

```python
@parallel
@arena(1024)
class Buffer(Stream):
    def write(self, data):
        return self.append(data)

@cached
def find_first(items, predicate):
    for item in items:
        if predicate(item) and not item.expired:
            return item
    return None

def withdraw(account, amount):
    if amount > 0 and amount < account.balance and not account.frozen:
        account.balance = account.balance - amount
        return True
    return False
```

## Implemented

### Runtime
- [x] Reference-counted memory manager with cycle detection
- [x] Arena allocator primitives
- [x] Value representation — new `value.h`/`value.c` module with `Value` tagged union and `ValueKind` enum (NONE, BOOL, INT, FLOAT, STRING); constructors for each variant, destructor freeing owned string buffers, `value_to_string` debug printer, `value_equals` for structural comparison; foundation for the tree-walking interpreter — every literal will produce a Value, every expression will evaluate to a Value, every variable will store a Value
- [x] Expression evaluation — new `evaluator.h`/`evaluator.c` module with tree-walking `evaluate(ASTNode*, Environment*) → Value`; handles all expression forms (literals, identifier lookup via `env_get`, arithmetic with numeric promotion, string concatenation, comparisons, short-circuit logical `and`/`or`, unary `not`/`-`/`+`, grouping, ternary); `value_clone` used on identifier lookup to give caller owned Value; runtime errors (division by zero, undefined variable, type mismatch) print to stderr and return `VAL_NONE`; ownership discipline: every temporary Value destroyed before returning, no string leaks
- [x] Statement evaluation — `evaluate_statement(ASTNode*, Environment*) → StmtResult` in `evaluator.c` handles statement forms; returns `StmtResult { value, signal }` where `StmtSignal` is `SIGNAL_NORMAL`/`SIGNAL_RETURN`/`SIGNAL_BREAK`/`SIGNAL_CONTINUE` — one enum field replaces a growing set of boolean flags; return/break/continue signals propagate up through nested blocks until consumed by the enclosing function call or while loop; `AST_EXPRESSION_STMT` evaluates wrapped expression; `AST_ASSIGNMENT` evaluates RHS and `env_assign` to target identifier; `AST_IF` executes then_block or else_block based on `is_truthy`; `AST_WHILE` loops while condition truthy, honoring break/continue/return signals from body; `AST_RETURN` produces SIGNAL_RETURN; `AST_BREAK` produces SIGNAL_BREAK; `AST_CONTINUE` produces SIGNAL_CONTINUE; `AST_FUNCTION_DEF` creates FunctionValue capturing current env as closure; `AST_MODULE` and `AST_BLOCK` iterate statements checking signal each step; `AST_PASS` no-op; `AST_FOR` and `AST_CLASS_DEF` return runtime error (Session 5b + 6)
- [x] Environment (scope) — new `environment.h`/`environment.c` module with `Environment` struct chaining scopes via parent pointers; operations: `env_create` (NULL parent for global, otherwise nested), `env_destroy` (frees own bindings, does not touch parent), `env_define` (adds/overwrites in current scope), `env_get` (walks parent chain, returns non-owning `Value*` or NULL), `env_assign` (walks chain to update existing binding, defines in current scope if not found - Python's default semantics); linear-array storage with linear search (small scopes make hash map unnecessary overhead); full ownership contract: env owns name strings and bindings; foundation for statement evaluation
- [x] REPL (interactive statement + expression evaluator) — `rhelix.c` main entry point; `./build/rhelix` opens a `rhelix>` prompt with multi-line block support (lines ending in `:` trigger continuation prompt `... ` until blank line ends the block, enabling `def`/`if`/`while`/`for`/`class` blocks); parses via `parser_parse_module` (handles statements AND bare expressions), evaluates against a persistent global Environment that survives across lines; Python REPL semantic: expression statements echo, assignments silent; runtime errors continue the loop without crashing; variables persist across lines with dynamic re-typing; function definitions persist across lines (module AST intentionally leaked because FunctionValue holds pointers into the AST that must outlive their creating line - future GC will fix)
- [x] Functions, closures, and recursion — `FunctionValue` struct (definition, closure, name) in `value.h`; `VAL_FUNCTION` in `ValueKind`; `value_function` constructor; `AST_FUNCTION_DEF` captures defining Environment as closure and binds function to its name; `AST_CALL` in `eval_call` evaluates callee, checks arity, creates child env with closure as parent, binds parameters to argument Values, executes body as block, unwinds cleanly on return via `StmtResult` propagation; child env destroyed after call so parameters and locals are freed; recursion works because functions can reference themselves in their own closure; closures capture LIVE references — later mutations to enclosing environment visible at next call
- [x] Native functions (C built-ins) — new `VAL_NATIVE` kind and `NativeFunction` struct (name, C function pointer, arity) in `value.h`; separate from `VAL_FUNCTION` so future method dispatch and callable semantics stay clean; `eval_call` dispatches native separately (arity check, evaluate args into stack array, call C fn, clean up); new `value_to_display` in `value.c` produces user-facing output (strings unquoted, unlike `value_to_string`'s debug format); new `src/runtime/native_fns.h`/`native_fns.c` module houses built-in implementations; `native_fns_install(global)` called at REPL startup registers all natives in the global environment; 10 built-ins shipped: `print` (variadic — args separated by spaces, newline-terminated), `len` (string length; lists/dicts pending), `str`/`int`/`float`/`bool` (type conversions with graceful error handling — `int("5abc")` reports invalid literal rather than silently returning 5), `type` (returns type name string: "none"/"bool"/"int"/"float"/"string"/"function"/"native"), `abs`/`max`/`min` (numeric utilities; max/min variadic with ≥1 arg requirement), `range(stop)`/`range(start, stop)`/`range(start, stop, step)` (lazy `VAL_RANGE` with constant memory regardless of size — right design for future @parallel/@arena primitives)
- [x] Range + for loops — new `VAL_RANGE` kind with `RangeValue` struct (start, stop, step, current) owned by the Value (unlike immortal VAL_FUNCTION/VAL_NATIVE); `value_range` constructor allocates on heap; `value_destroy`/`value_clone` honor ownership; `value_to_string` prints `range(start, stop, step)`; `value_equals` compares start/stop/step (ignores iteration cursor); `AST_FOR` fully wired — evaluates iterable, requires VAL_RANGE, validates step != 0, iterates with correct direction based on step sign (ascending for step>0, descending for step<0); loop variable `env_assign`'d in current scope each iteration (Python semantic — no new scope, loop var persists after loop); honors SIGNAL_BREAK/CONTINUE/RETURN from body; `native_range` is variadic (1-3 int args) with Python semantics
- [x] File execution mode — `./build/rhelix program.rh` runs a RHelix source file end-to-end; `load_file(path)` reads a file into a malloc'd buffer with graceful error handling (file-not-found, read failures, OOM all produce diagnostics to stderr); shebang lines (`#!...`) are blanked out silently so the parser skips them while line numbers in error messages stay accurate; `run_file(path)` tokenizes, parses, creates a fresh global env with natives, evaluates the module and discards the final value (file execution is not a REPL — only explicit `print()` produces output, matching Python's `python file.py` semantics); `main` now takes argc/argv, dispatches to `run_file(argv[1])` when a file is given and falls through to the REPL otherwise; exit codes: 0 = clean, 1 = parse/runtime error, 2 = file I/O error
- [x] Test suite — `tests/` directory with 12 `.rh` test files paired with `.expected` output files covering every shipped feature (arithmetic, strings, comparisons, conditionals, while/break/continue, for/range, functions, recursion, closures, builtins, composition); `tests/run_tests.sh` runs the whole suite with PASS/FAIL diffs; serves as regression tests, demo library, and executable documentation of what RHelix actually does; `tests/known_issues/` holds `.rh` files for documented bugs not yet fixed (currently: nested closures that reference their enclosing function's locals after that function returns)
- [x] Indexing and subscript assignment — `AST_SUBSCRIPT` wired in the evaluator; `xs[i]` reads list elements with Python-style negative indexes (`xs[-1]` is the last item); `word[i]` returns a one-character string; `xs[i] = v` and nested `grid[i][j] = v` work via `resolve_place`, which returns a pointer into live storage instead of a copy; reads borrow the container from the environment rather than deep-copying the whole list; out-of-range, non-integer, non-subscriptable, and string-assignment cases report clean runtime errors and execution continues

### Lexer
- [x] Full Python-style indentation tracking (INDENT/DEDENT emission)
- [x] Multi-level dedent handling, blank/comment-line skipping
- [x] EOF dedent closure for unclosed blocks
- [x] Full token set including lambdas (`=>`) and pipelines (`|>`)
- [x] Keyword recognition: `def`, `class`, `if`, `else`, `while`, `for`, `in`,
      `return`, `pass`, `break`, `continue`, `and`, `or`, `not`,
      `True`, `False`, `None`, `with`, `as`

### AST
- [x] Tagged union representation with line/column tracking on every node
- [x] Owned-children memory model with recursive destructor
- [x] Pretty-printer for debugging

### Parser
- [x] Recursive descent with eight precedence levels
      (logical_or, logical_and, equality, comparison, term, factor, unary, postfix)
- [x] Left-associative binary operators, right-associative unary
- [x] Parenthesized grouping
- [x] First-error-wins reporting with line/column information

### Statement parsing
- [x] Module / statement sequence with blank-line tolerance
- [x] Block parser consuming INDENT/DEDENT
- [x] Assignment, return, expression statements
- [x] Control flow: `if/else`, `while`, `for ... in`
- [x] Loop control: `break` and `continue`
- [x] `elif` chains (parsed as nested if/else, no new AST node)
- [x] Assignment to attributes and subscripts (`self.x = v`, `arr[i] = v`)
- [x] Augmented assignment (`+=`, `-=`, `*=`, `/=`, `%=`) with Identifier, Attribute, and Subscript targets
- [x] `with` blocks with optional `as` binding (`with arena(1024) as buf:`)
- [x] Pipeline operator (`|>`) with left-associative chaining (`data |> clean |> transform`)
- [x] Lambda expressions — unparenthesized single-param (`x => body`) and parenthesized multi-param (`(x, y) => body`)
- [x] `pass` statement for empty bodies
- [x] `assert` statement — `assert condition` or `assert condition, message`; new AST_ASSERT node with condition and optional message expression; walker recurses into both for name resolution and type inference; runtime semantics (raising on false condition) deferred to code generation
- [x] Function declarations (`def`) with parameter and return type annotations
- [x] Compound type annotations (`List[int]`, `Dict[str, int]`, nested forms) via subscript reuse
- [x] Class declarations with method bodies
- [x] Class inheritance (single and multiple base classes)
- [x] Decorators on functions and classes (stacked, with optional arguments)

### Expression parsing
- [x] All arithmetic, comparison, and equality operators
- [x] Logical operators (`and`, `or`, `not`) with correct precedence:
      `not` binds tightest, then `and`, then `or` — comparison binds
      tighter than `and`, matching most C-family languages
- [x] Function call expressions (postfix `()` with comma-separated args)
- [x] Chained calls (`foo()()`)
- [x] Subscripts (`arr[i]`) — chains naturally to `arr[i][j]`
- [x] Collection literals — lists (`[1, 2, 3]`), dicts (`{"a": 1, "b": 2}`), nested and mixed types, trailing commas allowed
- [x] Membership operators (`in`, `not in`) — comparison-level precedence; `not in` handled via two-token lookahead producing `Unary(NOT, Binary(IN, ...))` — no new AST nodes
- [x] Identity operators (`is`, `is not`) — comparison-level precedence; `is not` handled as two-token post-consumption pattern; both wrap into `Unary(NOT, Binary(IS, ...))` — same shape as `not in`, no new AST nodes
- [x] Ternary conditional expressions (`x if cond else y`) — precedence below pipeline, right-associative when chained (`a if b else c if d else e` groups as `a if b else (c if d else e)`); new AST_TERNARY node with then/condition/else fields
- [x] Attribute access (`obj.field`) — chains naturally to `obj.a.b.c`
- [x] Method calls (`obj.method(args)`) via Attribute + Call composition
- [x] Free composition of all postfix forms: `obj.method(arg).field[0]`

### Semantic Analysis
- [x] Scope tracking foundation — SemanticAnalyzer walks the AST maintaining a linked-list scope stack
- [x] Scope kinds: MODULE, FUNCTION, CLASS, BLOCK, LAMBDA — each scope-creating construct pushes its own kind
- [x] Push/pop discipline verified balanced across nested structures (tested to depth 5 through class → method → with → if → for chain)
- [x] Exhaustive AST node dispatch — new node types produce compile-time warnings if unhandled
- [x] Symbol tables per scope (linked-list buckets, prepend for shadowing, O(1) insert)
- [x] Symbol kinds — SYM_VARIABLE, SYM_PARAMETER, SYM_FUNCTION, SYM_METHOD, SYM_CLASS — populated during AST walk at 6 sites; methods distinguished from functions by class-scope check
- [x] Name resolution — identifier references looked up in the scope chain; undefined names reported as errors with source location; `error_count` tracked on `SemanticAnalyzer`
- [x] break/continue validation — new SCOPE_LOOP_BODY kind pushed by while/for; is_inside_loop walks parent scopes, stops at function/lambda/class boundaries (Python semantics)
- [x] return validation — is_inside_function walks scope chain looking for SCOPE_FUNCTION or SCOPE_LAMBDA; return outside a function-like scope reports 'return outside function' error with source location
- [x] Redeclaration warnings — `semantic_warning` infrastructure separate from `semantic_error` (non-fatal, tracked as `warning_count`); functions, methods, and classes redefined in the same scope emit warnings with previous-definition line info; variable reassignment does not warn (normal Python)
- [x] Function call arity checking — first "type-checking-adjacent" check; Symbol now carries `param_count`; AST_CALL walker validates argument count against callee's declared arity when callee is a bare identifier resolving to SYM_FUNCTION or SYM_METHOD; skips attribute-callee, subscript-callee, and variable-held-function safely rather than false-positive
- [x] Type representation foundation — new `types.h`/`types.c` module with `Type` struct and `TypeKind` enum (INT, FLOAT, STRING, BOOL, NONE, ANY, LIST, DICT, FUNCTION); recursive `type_from_annotation` converts AST annotations to Types (compound generics nest naturally); `type_of_literal` infers primitives from literal AST nodes; Symbol carries `Type* type` populated at all definition sites (variables, params, functions, methods, classes); debug output shows types on every symbol (`PARAMETER items [List[int]]`, `FUNCTION add [(int, int) -> int]`)
- [x] Expression type inference — `type_of_expression` walks any expression AST and returns a fresh Type; propagates types through arithmetic (with int→float promotion and string concat), comparisons and logical ops (bool), function calls (callee's return type), subscripts (List's element or Dict's value), collection literals (consistent element type or ANY), ternaries (same-type or ANY), lambdas (function type with ANY params); emits type errors at inference time for invalid arithmetic (`int + str`, `-"hello"`); ownership: every returned Type is a clone the caller frees, no dangling pointers when scopes pop
- [x] Assignment type checking — new `type_declared` bit on Symbol distinguishes annotation-declared types (create contracts) from inferred or placeholder types (allow flexible reassignment); AST_ASSIGNMENT rebind path compares RHS type against existing declared type via `type_equals`; ANY on either side is wildcarded to prevent double-errors on undefined names; declared type wins over subsequent assignments (rebind never mutates the symbol's declared type); catches `def foo(x: int): x = "hello"` and similar annotation-violating patterns
- [x] Return type checking — completes the type checking phase; enclosing function's declared return type carried on the scope stack (`function_return_type` field on Scope); AST_RETURN compares inferred return expression's type against the current function's declared return type via `current_function_return_type` helper walking outward through scope chain; bare `return` treated as returning `None` (matches Python); nested functions independently check against their own declaration; ANY-as-wildcard rule applies as elsewhere
- [x] Empty collection compatibility — `TYPE_EMPTY_LIST` and `TYPE_EMPTY_DICT` variants distinguish empty literals from heterogeneous-with-any collections; `type_equals` treats empty variants as compatible with any list/dict of matching kind; resolves the design-debt case where `def foo() -> List[int]: return []` would otherwise emit a false positive

## In Progress

### Interpreter
- [ ] Inheritance and `super()`
- [ ] Bound methods
- [ ] Dict literals
- [ ] Cycle collection for reference cycles

### Backend
- [ ] Code generation

## Known Issues

- **Reference cycles leak memory.** Lists, functions, and environments are reference counted, and refcounting can't free cycles: a nested function and the scope it closes over keep each other alive, as does a list that contains itself (`xs[0] = xs`). This leaks memory but never crashes. Planned fix: a cycle collector (candidate G).
- **No `global` or `nonlocal`.** Assignment inside a function always creates a local, so a function can read a global but can't rebind it. Changing elements of a global list (`data[0] += 1`) works.
- **List equality is identity.** `[1, 2] == [1, 2]` is false because lists compare by identity, not contents.
- **Column numbers in error messages are sometimes off by one.**
- **Methods don't stay attached to their object.** `p.move(1, 2)` works, but `m = p.move` gives the plain function without `p`, so calling `m(1, 2)` later fails. Planned fix: bound methods (candidate I).
- **No inheritance yet.** `class Dog(Animal):` parses but reports a runtime error. Planned: candidate H.
- **Class-level names are visible inside methods.** A method can refer to a class variable by its bare name; Python requires `self.name` or `ClassName.name`.
- **`type()` doesn't know newer types.** It returns `"unknown"` for lists, classes, and instances.
- **Three semantic tests fail.** "Loop variable used in body", "break inside for", and "break inside nested for-if" loop over an undefined `items`. They predate name resolution; the code is fine, the tests need `items` defined. Planned: candidate J.

## Build and Test

Requires `gcc` (or `clang`) and `make`. No other dependencies.

```bash
make                    # Build runtime, compiler, and the rhelix interpreter
make clean              # Remove all build artifacts
./tests/run_tests.sh    # Run the .rh program test suite
./build/rhelix          # Start the REPL
./build/rhelix file.rh  # Run a program
```

C unit test suites: `make test`, `make test-lexer`, `make test-parser`, `make test-semantic`, `make test-value`, `make test-evaluator`, `make test-environment`.


## Project Structure
RHelix/

├── Makefile
├── README.md
├── src/
│   ├── runtime/
│   │   ├── memory_manager.h
│   │   ├── memory_manager.c
│   │   └── test_memory.c
│   └── compiler/
│       ├── token.h
│       ├── token.c
│       ├── lexer.h
│       ├── lexer.c
│       ├── ast.h
│       ├── ast.c
│       ├── parser.h
│       ├── parser.c
│       ├── test_lexer.c
│       └── test_parser.c
└── build/        (gitignored; generated by make)

## Design Decisions

**Tagged union AST.** Every AST node is a `ASTNode` struct with a type tag and
a union of payloads. This is the C idiom for sum types. It costs a switch
statement at every traversal site, but it gives precise memory layout and
catches missing cases via `-Wswitch` warnings.

**Owned-children memory model.** Each AST node owns its children. `ast_destroy`
recursively frees the entire tree top-down. Strings in nodes (identifier
names, string literals) are `strdup`'d on creation. No reference counting on
the AST itself — it is built once during parsing and freed once after use.

**Recursive descent over Pratt parsing.** Each precedence level is a function
that calls the next-higher level. The grammar is encoded in the call structure.
Less elegant than Pratt for very expressive operator sets, but easier to read,
easier to extend, and matches the *Crafting Interpreters* presentation that
this project follows.

**Postfix layer composes uniformly.** Function calls, subscripts, and
attribute access all live in one `call()` function as branches of a single
`while` loop. The loop keeps wrapping the current expression in a new node
as long as it sees `(`, `[`, or `.`. Chains like `obj.method().field[0]`
parse correctly without any special-case code — the same loop runs four
times. Decorators reuse the same `call()` function to parse what follows
`@`, which is why `@name`, `@name(args)`, `@module.name`, and
`@module.name(args)` all work without new parser code.

**Logical operators share existing AST nodes.** `and` and `or` produce
`AST_BINARY` nodes with new token types in the operator field; `not` produces
`AST_UNARY` with `TOKEN_NOT`. No new AST node types were added — the precedence
chain grew by two functions (`logical_or` and `logical_and`) and `unary`
extended its check to include `TOKEN_NOT`. This is a useful reminder that
new operators rarely need new AST shapes — most fit into the binary/unary
buckets that already exist.

**Decorator names are not lexer keywords.** `@arena` and `@parallel` are
significant to RHelix's design, but at parse time they are ordinary
identifiers. The semantic analyzer is where these names will pick up
memory-region and parallelism meanings. Reserving them in the lexer would
prevent legitimate use of `arena` or `parallel` as identifiers in non-decorator
contexts.

**First-error-wins parsing.** When the parser hits an error, it sets a flag
and stops. Later errors are not reported because they are usually noise
cascading from the first one. Panic-mode recovery is a future enhancement.

**No external dependencies.** The compiler is pure C11. Standard library only.
Linked against the project's own runtime library for memory management
utilities.

## Recent Progress

- ✅ Lexer with full indentation handling
- ✅ AST module (tagged union representation)
- ✅ Expression parser with operator precedence
- ✅ Module + statement parser foundation
- ✅ Block parser using INDENT/DEDENT
- ✅ Control flow: `if/else`, `while`, `for` (with `in` keyword)
- ✅ Function call expressions (chained calls supported)
- ✅ Function declarations with parameter and return type annotations
- ✅ Subscripts and attribute access (chained postfix data access)
- ✅ Class declarations with methods and class-level attributes
- ✅ Inheritance and `pass` statement
- ✅ Decorators on functions and classes (uniform postfix expression after `@`)
- ✅ Loop control: `break` and `continue`
- ✅ Logical operators (`and`, `or`, `not`) with precedence integration
- ✅ Assignment to attributes and subscripts (class methods can mutate state)
- ✅ `elif` chains for clean multi-way branching
- ✅ `with` blocks with optional `as` binding (RHelix performance-primitive surface complete)
- ✅ Pipeline operator (`|>`) with correct precedence (arithmetic and logic bind tighter)
- ✅ Lambda expressions — both unparenthesized single-param (`x => body`) and parenthesized multi-param (`(x, y) => body`) forms
- ✅ Parenthesized multi-param lambdas — lookahead-based disambiguation from grouping
- ✅ Semantic analyzer foundation — new compiler phase with scope tracking; five scope kinds, exhaustive AST walker, balanced push/pop verified
- ✅ Compound type annotations (`List[int]`, `Dict[str, int]`, nested forms) — completes original frontend scope
- ✅ Symbol tables per scope with population during AST walk — five symbol kinds, method-vs-function distinction working
- ✅ Name resolution — first user-visible semantic check; undefined names reported with source location
- ✅ Augmented assignment (`+=`, `-=`, `*=`, `/=`, `%=`) — realistic accumulator and state-mutation patterns now parse
- ✅ break/continue validation — first "context check" semantic error; function boundaries respected so break doesn't escape into an outer loop across a def
- ✅ Collection literals — lists, dicts, arbitrary nesting, real serialization patterns (`return {"count": self.count}`) parse cleanly
- ✅ return validation — 'return' now caught outside function/lambda scopes; innermost-function-wins semantics verified via nested-function test
- ✅ Membership operators — `x in items`, `x not in banned`, real permission-check code (`user.role in {"admin": True}`) parses cleanly
- ✅ Redeclaration warnings — first non-fatal semantic check; `semantic_warning` infrastructure lets analyzer distinguish "definitely wrong" (errors) from "probably wrong" (warnings) with `warning_count` tracked separately
- ✅ Identity operators (`is`, `is not`) — mirrors `in`/`not in` at same precedence; unified handling of both two-token negation patterns; real null-check code (`if self.store is not None and key in self.store:`) parses cleanly
- ✅ Function call arity checking — first "type-checking-adjacent" semantic check; catches the classic "refactor drops a parameter" bug at parse time via Symbol.param_count populated at function definition and checked at call sites
- ✅ Ternary expressions (`x if cond else y`) — right-associative when chained; real safe-dictionary-lookup patterns (`return self.store[key] if key in self.store else None`) parse cleanly with ternary + `in` + subscript composing
- ✅ Type representation foundation (Session 1 of type checking) — Types are first-class in the analyzer; every Symbol carries its declared or inferred Type; annotations parse into full Type trees including nested compound generics; debug output surfaces types everywhere for verification
- ✅ Expression type inference (Session 2 of type checking) — every expression can now be typed; arithmetic errors fire at the point of discovery; types propagate through calls (`result = format(parse("42"))` correctly infers `[str]` end-to-end); collection literals get their element types (`[1,2,3]` → `List[int]`); foundation for Sessions 3-4 which compare inferred vs declared types
- ✅ Assignment type checking (Session 3 of type checking) — annotation contracts are now enforced; typed parameter reassigned to wrong-type value emits `[semantic] cannot assign 'X' to 'name' of type 'Y'`; `type_declared` bit separates declared contracts from inferred types (module-level `x = 5; x = "hello"` stays permissive); real proof point catches refactor-changes-annotation bug where old debug string assignment now fails
- ✅ `assert` statement — new AST_ASSERT node parses `assert condition` and `assert condition, message`; semantic walker recurses for name resolution and type inference; realistic function-precondition pattern (`assert rate > 0.0, "rate must be positive"`) parses cleanly with typed params and message expressions composing
- ✅ Return type checking (Session 4 of type checking) — **type checking phase complete**; return-site errors like `returned 'str' from function declared to return 'int'` fire correctly; bare `return` checked against declared return type; nested functions work independently; empty collections properly compatible with any typed slot
- ✅ Empty collection compatibility — TYPE_EMPTY_LIST and TYPE_EMPTY_DICT distinguish empty literals from heterogeneous collections; empty `{}` and `[]` now satisfy any typed slot they're placed in
- ✅ Value representation (Session 1 of interpreter phase) — runtime Values are first-class; VAL_NONE/BOOL/INT/FLOAT/STRING with constructors, destructor, debug printer, equality; 33 tests all passing; clean runtime/compiler separation (Types are compile-time in types.c, Values are runtime in value.c)
- ✅ Expression evaluation (Session 2 of interpreter phase) — **RHelix runs code**; `evaluate(ASTNode*)` walks any expression AST and produces a Value; `2 + 3` actually computes to `5`, `(2 + 3) * 4` to `20`, `"hello " + "world"` to `"hello world"`, short-circuit logical works correctly, ternary evaluates only the selected branch; 28 tests all passing; runtime errors emit diagnostics without crashing
- ✅ REPL (Session 2 of interpreter phase, follow-on) — interactive expression evaluator, `./build/rhelix` opens a `rhelix>` prompt; type `2 + 3` and see `5`, type `(10 + 5) * 2` and see `30`, type `"hello " + "world"` and see the concatenated string; exit on Ctrl+D or `exit`; first hands-on interactive use of RHelix
- ✅ Environment for variable scope (Session 3a of interpreter phase) — runtime `Environment` primitive with parent-chain lookup, define/get/assign operations, full ownership contract; 34 tests all passing; foundation for Session 3b (statements)
- ✅ Statement evaluation + REPL upgrade (Session 3b of interpreter phase) — **RHelix is now a real language**; `x = 5` at REPL then `x + 1` produces `6`; variables persist across REPL lines; assignment silent, expressions echo; `if` statements execute correctly; `value_clone` added for safe cross-scope Value copies; test_evaluator.c updated (31 tests, all passing including 3 new identifier-lookup tests)
- ✅ Functions, closures, and recursion (Session 4 of interpreter phase) — **RHelix supports first-class functions**; `def double(n): return n * 2` then `double(5)` produces `10`; recursion works — `def fact(n): return 1 if n <= 1 else n * fact(n - 1)` then `fact(5)` produces `120`; closures capture live environment references (change enclosing `x`, function sees new value); multi-line REPL added to accept block-structured input; StmtResult return-flag pattern enables clean return propagation through nested blocks
- ✅ While loops with break/continue (Session 5a of interpreter phase) — `while i < 5: i = i + 1` loops until falsy; `break` exits the loop cleanly, `continue` skips to next iteration; refactored `StmtResult.returned` bool into `StmtResult.signal` enum (SIGNAL_NORMAL/RETURN/BREAK/CONTINUE) — one field says what happened, mutually exclusive, extensible; AST_BLOCK propagates any non-normal signal up to enclosing scope, enabling break/continue to escape nested if-inside-while patterns
- ✅ Native functions + print built-in (Session 6a of interpreter phase) — **RHelix demos can now show their work**; new VAL_NATIVE kind separate from VAL_FUNCTION for design cleanliness; `print("hello")` → `hello`, `print(1, 2, 3)` → `1 2 3`, `def greet(n): print("hi " + n); greet("Richard")` → `hi Richard`; foundation (native_fns.h/c + install pattern) makes each new built-in a small addition
- ✅ Standard library basics (Session 6b of interpreter phase) — 8 new natives shipped: `len("hello")` → `5`, `str(42)` → `"42"`, `int("42")` → `42` (with `int("5abc")` → graceful error, not silent truncation), `float("3.14")` → `3.14`, `bool(0)` → `false`, `type(42)` → `"int"`, `abs(-7.2)` → `7.2`, `max(1, 2, 3)` → `3`, `min(5, 3, 8, 1)` → `1`; variadic max/min use `value_clone` to return owned Value; error cases print to stderr and return None gracefully
- ✅ Removed dead `assignment_statement` function from parser — persistent `-Wunused-function` warning that had been nagging every build since the type checking phase is finally gone; superseded long ago by `expression_statement`'s parse-then-classify approach, forward declaration and function body both deleted; all 102 tests across value/evaluator/environment suites still pass
- ✅ Range + for loops (Session 6c of interpreter phase) — **RHelix runs real programs**; `for i in range(5): print(i)` → prints 0 through 4; `range(2, 7)`, `range(0, 10, 2)`, `range(10, 0, -2)` (negative step) all work; break and continue work in loops; the proof — `def sum_to(n): total = 0; for i in range(n + 1): total = total + i; return total` then `sum_to(10)` → `55` composes six interpreter features (user function, closure capture, for loop, range iterable, assignment, return) into a working algorithmic program; VAL_RANGE is lazy (constant memory for `range(1_000_000)`) rather than eager list expansion — right design for the roadmap through performance primitives; end of interpreter phase as originally scoped
- ✅ File execution mode — `./build/rhelix program.rh` runs a `.rh` source file end-to-end; the proof is a Fibonacci program that composes functions, recursion, for loops, range, and print in one file (`def fib(n): return n if n <= 1 else fib(n-1) + fib(n-2)`, then `for i in range(10): print(fib(i))` → `0 1 1 2 3 5 8 13 21 34`); unlocks longer demos, shareable programs, test files, screenshot-worthy multi-function examples; shebang lines handled silently; graceful error handling for missing/unreadable files with exit code 2; first session back after the Session 6c milestone, running at the new weekly cadence during the American Economics book writing period
- ✅ Test suite with 12 passing tests — `tests/` directory holds `.rh` source files paired with `.expected` output files covering every shipped feature: hello, arithmetic, strings, comparisons, conditionals, while loops with break/continue, for loops with all three range forms, functions, recursion (`fib(15)` → `610`, `fact(10)` → `3628800`), top-level closures, all 10 built-ins, and a composition capstone (`sum_to`, `sum_evens_to`, `count_down`); `tests/run_tests.sh` runs the whole suite with PASS/FAIL diffs and clean summary; `tests/known_issues/nested_closures.rh` documents a legitimate bug surfaced by the suite — nested function definitions capture a FunctionValue pointer to their enclosing call_env which gets destroyed when the outer function returns, dangling the closure (needs refcount or GC on Environments to fix properly)
- 📝 Correction — the "parser literal bug" referenced in earlier 🚧 entries never existed; RHelix uses Python 3 capitalization for literals (`True`/`False`/`None`), and the parser handles them correctly in all positions; the "bug" we had been documenting was actually six weeks of me typing lowercase at the REPL and misreading the resulting `undefined variable` errors as a parser issue; test suite caught the real story
- ✅ List and string indexing — `nums[0]`, `nums[-1]`, `word[0]`, `nums[1] = 99`, `grid[0][1] = 9`; `resolve_place` gives assignment a pointer into live storage, the foundation augmented assignment (`+=`) will reuse; test suite grows to 14 passing with `tests/indexing.rh`; also found and fixed a Makefile with no `clean` rule and an interpreter target missing from `all`, which had let a two-week-old `build/rhelix` silently run the tests
- ✅ Augmented assignment — `+=`, `-=`, `*=`, `/=`, `%=` on variables, list elements, and nested elements (`grid[1][0] += 10`) via `resolve_place`; `eval_arithmetic` now takes the operator as a parameter; a failed operation keeps the old value instead of storing None
- ✅ Python scoping rules — assignment and loop variables inside a function now bind locally instead of overwriting a global of the same name (`x = 1; def f(): x = 2` leaves global `x` at 1); `x += 1` requires `x` in the current scope; new `env_get_local`; also fixed an augmented-assignment case that had been pasted inside `AST_ASSIGNMENT`
- ✅ Shared lists — `ListValue` is reference counted; `b = a` and function arguments share the same list, so `zero_first(nums)` changes the caller's list like Python
- ✅ Nested closures fixed — Environments and FunctionValues are reference counted; a function keeps its defining scope alive after the outer call returns, so `make_adder` and `make_counter` patterns work and independent counters stay independent; retires the long-standing nested-closure known issue; 18 program tests and all seven C test suites passing
- ✅ Classes, instances, and attributes — new reference-counted `VAL_CLASS` and `VAL_INSTANCE`; a class body runs in its own scope, which becomes the class's attribute table; `p.x` reads instance fields first, then the class; `p.x = v`, `p.y += 1`, nested `box.inner.x = 7` and `box.items[0] = 100`; class variables act as shared defaults, and `c.version += 1` copies the value onto the instance (Python semantics); instances are shared, so `q = p` and function arguments refer to the same object
- ✅ Methods, `self`, and `__init__` — `obj.method(args)` binds `obj` as the first parameter; `Point(3, 4)` creates an instance and runs `__init__`; methods can call other methods through `self`; new `invoke_function` helper shared by plain calls, methods, and `__init__`; the `withdraw` example this README has long shown as "parses without complaint" now runs; 20 program tests passing
- ✅ Un-reserved the original memory keywords — `move`, `alloc`, `stack`, `owned`, and `weak` were still in the lexer's keyword table even though the parser never used them, which made `def move(self, dx, dy):` a parse error; they are now ordinary names, the same treatment `arena` and `parallel` got earlier
-- 🚧 Next-session candidates: (H) inheritance — `class Dog(Animal):`, method lookup walks to the base class, `super()`; the parser already handles base classes; (E) dict literals via `VAL_DICT` — reuses the subscript and refcount machinery; (I) bound methods — `m = p.move` keeps `p` attached so `m(1, 2)` works later; (J) clean up three semantic tests that loop over an undefined `items` and have been failing since name resolution shipped; (D) error messages with source context lines; (G) cycle collection for reference cycles

## License

MIT. See `LICENSE`.

## Author

Richard Brown — [github.com/richardtbrownjr](https://github.com/richardtbrownjr)
