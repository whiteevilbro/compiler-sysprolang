#include "sema.h"

#include "parser.h"

#include <assert.h>

int check_statement(ASTNode* node) {
  return 0;
}

int check(Parser* parser) {
  ASTNode* node = parser->root;

  assert(node->kind == NK_PROGRAM);

  node = node->children;
  if (!node) {
    //todo: log empty programm error
    return 1;
  }

  return 0;
}
