#include "output.h"

#include "codegen.h"
#include "input.h"
#include "lexer.h"
#include "parser.h"
#include "vector/vector.h"

#include <stdio.h>

static const char* token_string[] = {
    [TK_NIL]   = "NIL",
    [TK_EOF]   = "EOF",
    [TK_EOS]   = "SEMI",
    [TK_ERROR] = "ERROR",

    [TK_IDENTIFIER] = "IDENT",
    [TK_VAL]        = "VAL",
    [TK_VAR]        = "VAR",
    [TK_RETURN]     = "RETURN",
    [TK_IF]         = "IF",
    [TK_ELSE]       = "ELSE",
    [TK_WHILE]      = "WHILE",
    [TK_BREAK]      = "BREAK",
    [TK_CONTINUE]   = "CONTINUE",
    [TK_EXTERN]     = "EXTERN",
    [TK_DEF]        = "DEF",
    [TK_CAST]       = "CAST",

    [TK_RIGHT_PARENTHESIS] = "RPAREN",
    [TK_LEFT_PARENTHESIS]  = "LPAREN",

    [TK_OP_PLUS]     = "PLUS",
    [TK_OP_MINUS]    = "MINUS",
    [TK_OP_ASTERISK] = "MULT",
    [TK_OP_SLASH]    = "DIV",
    [TK_OP_ASSIGN]   = "ASSIGN",
    [TK_COMMA]       = "COMMA",

    [TK_OP_EQ] = "EQ",
    [TK_OP_NE] = "NE",
    [TK_OP_LT] = "LT",
    [TK_OP_GT] = "GT",
    [TK_OP_LE] = "LE",
    [TK_OP_GE] = "GE",

    [TK_OP_AND] = "AND",
    [TK_OP_OR]  = "OR",
    [TK_OP_NOT] = "NOT",

    [TK_INT_LITERAL] = "INT",
    [TK_STR_LITERAL] = "STR",
    [TK_TRUE]        = "TRUE",
    [TK_FALSE]       = "FALSE",

    [TK_BLOCK_START] = "LBRACE",
    [TK_BLOCK_END]   = "RBRACE",

    [TK_COLON]  = "COLON",
    [TK_INT8]   = "INT8",
    [TK_INT16]  = "INT16",
    [TK_INT32]  = "INT32",
    [TK_INT64]  = "INT64",
    [TK_BOOL]   = "BOOL",
    [TK_STRING] = "STRING",
    [TK_VOID]   = "VOID",
};

static const char* ast_string[] = {
    [NK_PROGRAM]     = "Program",
    [NK_ERROR]       = "Error",
    [NK_RETURN]      = "Return",
    [NK_DECLARE]     = "Declare",
    [NK_INT_LITERAL] = "IntLiteral",
    [NK_IDENTIFIER]  = "Ident",
    [NK_BINARY_OP]   = "BinOp",
    [NK_UNARY_OP]    = "Unary",

    [NK_IF]             = "If",
    [NK_WHILE]          = "While",
    [NK_BREAK]          = "Break",
    [NK_CONTINUE]       = "Continue",
    [NK_BLOCK]          = "Block",
    [NK_BOOL_LITERAL]   = "BoolLiteral",
    [NK_STRING_LITERAL] = "StringLiteral",

    [NK_FUNC_DECL] = "ExternDecl",
    [NK_FUNC_DEF]  = "FuncDecl",
    [NK_CALL]      = "Call",
    [NK_CAST]      = "Cast",
};

size_t* binsearch(size_t* l, size_t* r, size_t v) {
  while (r - l > 1) {
    size_t* m = l + (r - l + 1) / 2;
    if (*m <= v)
      l = m;
    else
      r = m;
  }
  return l;
}

size_t binary_search(SizeVec* vec, size_t val) {
  size_t* l  = binsearch(vec->inner.data, ((size_t*) vec->inner.data) + vec->inner.len, val);
  size_t idx = l - (size_t*) vec->inner.data;
  return idx;
}

void output_tokens(const char* output_file, TokenList tokens, SizeVec* newlineVec) {
  FILE* output = fopen(output_file, "w");
  fputc('[', output);

  size_t len            = tokens.inner.len;
  size_t nlvi           = 0;
  size_t prev_offset    = 0;
  size_t current_offset = *vecGetPtr(newlineVec, nlvi);

  unsigned int line = 0, column = 0;
  for (size_t i = 0; i < len; i++) {
    Token* token = vecGetPtr(&tokens, i);
    fputs("{\"kind\":\"", output);
    fputs(token_string[token->kind], output);

    fputs("\",\"line\":", output);
    while (current_offset <= token->offset) {
      nlvi++;
      prev_offset    = current_offset;
      current_offset = *vecGetPtr(newlineVec, nlvi);
    }
    line   = nlvi;
    column = token->offset - prev_offset;

    fprintf(output, "%d", line);
    fputs(",\"column\":", output);
    fprintf(output, "%d", column + 1);
    fputc('}', output);
    if (i + 1 != len)
      fputc(',', output);
  }

  fputc(']', output);
  fflush(output);
  fclose(output);
}

void output_ast_r(FILE* output, ASTNode* ast, SizeVec* newlineVec) {
  fputc('{', output);

  if (ast->kind == NK_DECLARE && ast->data.asDeclaration.type == DT_PARAM) {
    // output_ast_r(output, ast->children, newlineVec);
    fprintf(output, "\"kind\": \"Param\",");
    // goto next;
  } else {
    fprintf(output, "\"kind\":\"%s\",", ast->kind == NK_BINARY_OP && ast->data.asBinaryOperator.kind == BOK_ASSIGN ? "Assign" : ast_string[ast->kind]);
  }
  size_t idx          = binary_search(newlineVec, ast->offset);
  unsigned int line   = idx + 1;
  unsigned int column = ast->offset - *vecGetPtr(newlineVec, idx) + 1;
  fprintf(output, "\"line\":%u,\"column\":%u,", line, column);

  if (ast->kind == NK_IDENTIFIER) {
    fprintf(output, "\"id\":\"%s\",", ast->data.asIndentifier.name);
  }

  fputs("\"elems\":[", output);
  if (ast->children) {
    if (ast->kind == NK_FUNC_DEF) {
      output_ast_r(output, ast->children->children, newlineVec); // name, params
      fputc(',', output);
      output_ast_r(output, ast->children->next, newlineVec); // body
    } else {
      output_ast_r(output, ast->children, newlineVec);
    }
  }
  fputs("]}", output);

  if (ast->next) {
    fputc(',', output);
    output_ast_r(output, ast->next, newlineVec);
  }
}

void output_ast(const char* output_file, ASTNode* node, SizeVec* newlines) {
  FILE* out_ast = fopen(output_file, "w");
  if (out_ast) {
    output_ast_r(out_ast, node, newlines);
  }
  fclose(out_ast);
}

int output_ll(const char* output_file, ASTNode* ast) {
  int status   = 0;
  FILE* out_ll = fopen(output_file, "w");

  if (out_ll)
    status |= generate_llvm_ir(out_ll, ast);
  else
    status |= -2;
  fclose(out_ll);
  return status;
}
