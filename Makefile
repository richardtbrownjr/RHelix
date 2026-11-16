# Makefile for RHelix
CC = gcc
CFLAGS = -Wall -Wextra -O2 -std=c11 -I./src/runtime -I./src/compiler
LDFLAGS =

# Directories
BUILD_DIR = build
SRC_DIR = src
RUNTIME_DIR = $(SRC_DIR)/runtime
COMPILER_DIR = $(SRC_DIR)/compiler

# Runtime files
RUNTIME_SRCS = $(RUNTIME_DIR)/memory_manager.c $(RUNTIME_DIR)/value.c  $(RUNTIME_DIR)/evaluator.c  $(RUNTIME_DIR)/environment.c  $(RUNTIME_DIR)/native_fns.c
RUNTIME_OBJS = $(BUILD_DIR)/memory_manager.o  $(BUILD_DIR)/value.o  $(BUILD_DIR)/evaluator.o  $(BUILD_DIR)/environment.o  $(BUILD_DIR)/native_fns.o
RUNTIME_TEST_SRC = $(RUNTIME_DIR)/test_memory.c

# Compiler files
COMPILER_SRCS = $(COMPILER_DIR)/token.c $(COMPILER_DIR)/lexer.c $(COMPILER_DIR)/ast.c $(COMPILER_DIR)/parser.c $(COMPILER_DIR)/semantic.c $(COMPILER_DIR)/types.c
COMPILER_OBJS = $(BUILD_DIR)/token.o $(BUILD_DIR)/lexer.o $(BUILD_DIR)/ast.o $(BUILD_DIR)/parser.o $(BUILD_DIR)/semantic.o $(BUILD_DIR)/types.o
LEXER_TEST_SRC = $(COMPILER_DIR)/test_lexer.c
PARSER_TEST_SRC = $(COMPILER_DIR)/test_parser.c
SEMANTIC_TEST_SRC = $(COMPILER_DIR)/test_semantic.c


.PHONY: all clean test test-lexer test-parser test-semantic runtime compiler

all: runtime compiler rhelix

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# Object file rules
$(BUILD_DIR)/memory_manager.o: $(RUNTIME_DIR)/memory_manager.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
$(BUILD_DIR)/value.o: $(RUNTIME_DIR)/value.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/evaluator.o: $(RUNTIME_DIR)/evaluator.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/environment.o: $(RUNTIME_DIR)/environment.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/native_fns.o: $(RUNTIME_DIR)/native_fns.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/token.o: $(COMPILER_DIR)/token.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/lexer.o: $(COMPILER_DIR)/lexer.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/ast.o: $(COMPILER_DIR)/ast.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/parser.o: $(COMPILER_DIR)/parser.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/semantic.o: $(COMPILER_DIR)/semantic.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/types.o: $(COMPILER_DIR)/types.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@
# Library targets
runtime: $(RUNTIME_OBJS)
	ar rcs $(BUILD_DIR)/librhelix_runtime.a $(RUNTIME_OBJS)
	@echo "Runtime library built successfully!"

compiler: $(COMPILER_OBJS)
	ar rcs $(BUILD_DIR)/librhelix_compiler.a $(COMPILER_OBJS)
	@echo "Compiler library built successfully!"

# Test targets
test: | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RUNTIME_SRCS) $(RUNTIME_TEST_SRC) -o $(BUILD_DIR)/test_memory
	./$(BUILD_DIR)/test_memory

test-lexer: | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(COMPILER_SRCS) $(LEXER_TEST_SRC) -o $(BUILD_DIR)/test_lexer
	./$(BUILD_DIR)/test_lexer

test-parser: | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(COMPILER_SRCS) $(PARSER_TEST_SRC) -o $(BUILD_DIR)/test_parser
	./$(BUILD_DIR)/test_parser

test-semantic: | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(COMPILER_SRCS) $(SEMANTIC_TEST_SRC) -o $(BUILD_DIR)/test_semantic
	./$(BUILD_DIR)/test_semantic

test-value: | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RUNTIME_SRCS) $(RUNTIME_DIR)/test_value.c -o $(BUILD_DIR)/test_value
	./$(BUILD_DIR)/test_value

test-evaluator: | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RUNTIME_SRCS) $(COMPILER_SRCS) $(RUNTIME_DIR)/test_evaluator.c -o $(BUILD_DIR)/test_evaluator
	./$(BUILD_DIR)/test_evaluator

test-environment: | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RUNTIME_SRCS) $(RUNTIME_DIR)/test_environment.c -o $(BUILD_DIR)/test_environment
	./$(BUILD_DIR)/test_environment

rhelix: | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(RUNTIME_SRCS) $(COMPILER_SRCS) $(RUNTIME_DIR)/rhelix.c -o $(BUILD_DIR)/rhelix
	@echo ""
	@echo "REPL built. Run with: ./$(BUILD_DIR)/rhelix"

clean:
	rm -rf $(BUILD_DIR)/*
