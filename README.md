# Simple C++ Compiler 🖥️

A compiler implementation in C++ focused on parsing **if / if-else statements** 
and their conditions, built as part of a compilers course.

**Presented to:** Dr. Emad Abdul Monem Kamel & Eng. Yahya Nasreldin Khaled

---

## Pipeline Overview

### 1. 🔤 Lexical Analysis (Flex)
- Tokenizes the source code into keywords, identifiers, literals, operators, 
  and punctuation
- Tracks line and column numbers for error reporting
- Skips whitespace and comments

### 2. 📐 Parsing (Bison — LALR)
- Implements a Context-Free Grammar (CFG) supporting:
  - Variable declarations and assignments
  - `if` / `if-else` statements
  - Blocks, expressions, and conditions
- Generates a bottom-up parsing trace

### 3. ✅ Semantic Analysis
- Symbol table tracks declared variables
- Detects use of undeclared variables
- Prevents redeclarations

### 4. 🔁 Three-Address Code (TAC) Generation
- Converts the AST into intermediate TAC representation
- Supports expressions, assignments, and conditional jumps with labels

### 5. ⚡ TAC Optimization
- **Constant Folding** — evaluates constant expressions at compile time
- **Constant Propagation** — substitutes known constant values
- **Common Subexpression Elimination** — avoids recomputing the same expression

---

## Tech Stack
- C++
- Flex (Lexer)
- Bison (Parser / LALR)

## How to Run
```bash
flex lexer.l
bison -d parser.y
g++ -o compiler lex.yy.c parser.tab.c
./compiler < input.txt
```

## Future Improvements
- Dead Code Elimination
- Support for loops and function definitions
- Full code generation (assembly/IR)
