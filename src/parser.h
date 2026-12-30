#ifndef PARSER_H
#define PARSER_H

// #include "hashmap/hashmap.h"
#include "lexer.h"

#include <stdint.h>

struct ASTNode;

typedef struct {
  int64_t value;
} IntLiteralData;

typedef struct {
  bool value;
} BoolLiteralData;

typedef struct {
  enum UnaryOperatorKind : unsigned char {
    UOK_NEG,
    UOK_NOT,
  } kind;
} UnaryOperatorData;

typedef struct {
  enum BinaryOperatorKind : unsigned char {
    BOK_ADD,
    BOK_SUBTRACT,
    BOK_MULTIPLY,
    BOK_DIVIDE,

    BOK_AND,
    BOK_OR,

    BOK_EQ,
    BOK_NE,
    BOK_LT,
    BOK_GT,
    BOK_LE,
    BOK_GE,

    BOK_ASSIGN,
  } kind;
} BinaryOperatorData;

typedef struct {
  enum DeclarationType : unsigned char {
    DT_VAL,
    DT_VAR,
    DT_PARAM,
  } type;
} DeclarationData;

typedef struct {
  //? could I use some kind of unique id here for better memory usage
  //? ofc, it shoud be generated in lexer, but question still stands
  const char* name;
} IdentifierData;

typedef struct {
  const char* filename;
} ProgramData;

typedef struct {
  char placeholder;
} ErrorData;

typedef struct {
  bool is_extern;
} FunctionDeclData;

typedef struct {
  bool is_terminal;
} BranchData;

typedef struct {
  const char* str;
} StringLiteralData;

typedef struct {
  bool imp_ret;
} FunctionDefData;

typedef struct {
  enum TypeKind : unsigned char {
    NIL_T = 0, // shouldn't come up anywhere
    NONTYPED_T,
    ERROR_T,

    INT8_T,
    INT16_T,
    INT32_T,
    INT64_T,
    BOOL_T,
    STRING_T,
    VOID_T,

    ANYINT_T, // proper type inferrence placeholder
  } tag;
} Type;

typedef struct ASTNode {
  enum NodeKind : unsigned char {
    NK_NIL = 0,
    NK_ERROR,
    NK_PROGRAM,

    NK_RETURN,
    NK_DECLARE,
    NK_IF,
    NK_WHILE,
    NK_BREAK,
    NK_CONTINUE,
    NK_BLOCK,

    NK_FUNC_DECL,
    NK_FUNC_DEF,
    NK_CALL, // seems like [], (), {} operators are generalisable, but is there a point? (for future redefinition?)

    NK_INT_LITERAL,
    NK_BOOL_LITERAL,

    NK_STRING_LITERAL,
    NK_CAST,

    NK_IDENTIFIER,
    NK_BINARY_OP,
    NK_UNARY_OP,
  } kind;

  Type type;
  size_t offset;

  struct ASTNode* next;
  struct ASTNode* children;

  union {
    IntLiteralData asIntLiteral;
    BoolLiteralData asBoolLiteral;
    UnaryOperatorData asUnaryOperator;
    BinaryOperatorData asBinaryOperator;
    DeclarationData asDeclaration;
    IdentifierData asIndentifier;
    ErrorData asError;
    ProgramData asProgram;
    FunctionDeclData asFunctionDecl;
    BranchData asBranchData;
    StringLiteralData asStringLiteralData;
    FunctionDefData asFunctionDef;
  } data;

} ASTNode;

typedef struct {
  Lexer* lexer;
  ASTNode* root;
} Parser;

void init_parser(Parser*, Lexer*);
int parse(Parser*, const char*);

#endif
