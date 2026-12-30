// clang-format off
#define _XOPEN_SOURCE 600
#include <features.h>
// clang-format on

#include "parser.h"

#include "./memory/managment.h"
#include "lexer.h"

#include <assert.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>


typedef uint8_t bindingPower;

typedef struct {
  bindingPower lbp;
  bindingPower rbp;
} BPPair;

typedef enum : unsigned char {
  // infix
  ADD      = 0,
  SUBTRACT = 1,
  MULTIPLY = 2,
  DIVIDE   = 3,
  ASSIGN   = 4,
  EQ       = 5,
  NE       = 6,
  LT       = 7,
  GT       = 8,
  LE       = 9,
  GE       = 10,
  AND      = 11,
  OR       = 12,
  //prefix
  NEG      = 13,
  NOT      = 14,
  // posfix
  CALL     = 15,
} OperatorKind;

static union {
  enum BinaryOperatorKind binary;
  enum UnaryOperatorKind unary;
  enum NodeKind other;
} operatorToASTKind[] = {
    [ADD]      = {.binary = BOK_ADD},
    [SUBTRACT] = {.binary = BOK_SUBTRACT},
    [MULTIPLY] = {.binary = BOK_MULTIPLY},
    [DIVIDE]   = {.binary = BOK_DIVIDE},
    [ASSIGN]   = {.binary = BOK_ASSIGN},
    [EQ]       = {.binary = BOK_EQ},
    [NE]       = {.binary = BOK_NE},
    [LT]       = {.binary = BOK_LT},
    [GT]       = {.binary = BOK_GT},
    [LE]       = {.binary = BOK_LE},
    [GE]       = {.binary = BOK_GE},
    [AND]      = {.binary = BOK_AND},
    [OR]       = {.binary = BOK_OR},
    // prefix
    [NEG]      = {.unary = UOK_NEG},
    [NOT]      = {.unary = UOK_NOT},
    // postfix
    [CALL]     = {.other = NK_CALL},
};

#define attachNext(prev, next) (prev).next = (next)
#define attachChild(parent, child) (parent).child = (child)

#define newNode() ((ASTNode*) smalloc(sizeof(ASTNode)))

// parsing
static int parse_return(Parser*, ASTNode**);
static int parse_decl(Parser*, ASTNode**);
static int parse_expr(Parser*, bindingPower, ASTNode**);
static int parse_statement(Parser*, ASTNode**, bool);
static int parse_if(Parser*, ASTNode**, bool);
static int parse_while(Parser*, ASTNode**);
static int parse_block(Parser*, ASTNode**, bool);
static int parse_cast(Parser*, ASTNode**);

static inline int parse_arg(Parser*, ASTNode**);
static int parse_function_decl(Parser*, ASTNode**);
static int parse_function(Parser*, ASTNode**);

static int parse_type(Parser*, Type*);

// creating various nodes
static inline ASTNode* new_program(size_t, const char*);
static ASTNode* make_error_node(const Token*);
static inline ASTNode* make_identifier_node(const Token*);
static inline ASTNode* make_literal_node(const Token*);
static inline ASTNode* make_unary_operator_node(const Token*);
static inline ASTNode* make_binary_operator_node(const Token*, OperatorKind);
static inline ASTNode* make_break_node(const Token*);
static inline ASTNode* make_continue_node(const Token*);
static inline ASTNode* make_decl_node(const Token*);

// helpers
static inline BPPair infix_binding_power(OperatorKind op);

void init_parser(Parser* parser, Lexer* lexer) {
  *parser = (Parser) {
      .lexer = lexer,
      .root  = NULL,
  };
}

int parse(Parser* parser, const char* source_filename) {
  int status   = 0;
  Lexer* lexer = parser->lexer;

  Token token;

  status           = peek_token(lexer, &token);
  ASTNode* program = new_program(token.offset, realpath(source_filename, NULL));
  parser->root     = program;

  // two-star programming
  ASTNode** last_statement = &(program->children);
  do {
    if (token.kind == TK_ERROR) {
      advance_token(lexer);
      peek_token(lexer, &token);
      continue;
    }
    status |= parse_function(parser, last_statement);
    if (*last_statement)
      last_statement = &((*last_statement)->next);
    peek_token(lexer, &token);
  } while (token.kind != TK_EOF);

  return status;
}

static int parse_return(Parser* parser, ASTNode** node) {
  int status = 0;
  Token token;
  get_token(parser->lexer, &token);
  assert(token.kind == TK_RETURN);

  ASTNode* ret_node = newNode();

  *ret_node = (ASTNode) {.kind = NK_RETURN, .offset = token.offset, .children = NULL, .next = NULL};
  peek_token(parser->lexer, &token);
  if (token.kind != TK_EOS)
    status = parse_expr(parser, 0, &ret_node->children);

  *node = ret_node;
  return status;
}

static int parse_decl(Parser* parser, ASTNode** node) {
  int status   = 0;
  Lexer* lexer = parser->lexer;

  Token token;
  get_token(lexer, &token);
  assert(token.kind == TK_VAL || token.kind == TK_VAR);

  ASTNode* decl_node = make_decl_node(&token);

  peek_token(lexer, &token);
  if (token.kind == TK_IDENTIFIER) {
    advance_token(lexer);
    decl_node->children = make_identifier_node(&token);
  } else {
    decl_node->children = make_error_node(&token);
    status |= 1;
  }

  // I REALLY NEED some form of expect_token atp
  // some macros maybe?

  peek_token(lexer, &token);
  if (token.kind == TK_COLON) {
    advance_token(lexer);
    status |= parse_type(parser, &decl_node->children->type);
  } else {
    decl_node->children->type = (Type) {.tag = ERROR_T}; // todo INFER_ME type
  }

  peek_token(lexer, &token);
  if (token.kind == TK_OP_ASSIGN) {
    advance_token(lexer);
    status |= parse_expr(parser, 0, &decl_node->children->next);
  } else {
    decl_node->children->next = make_error_node(&token);
    status |= 1;
  }

  *node = decl_node;
  return status;
}

static int parse_if(Parser* parser, ASTNode** node, bool is_loop) {
  int status   = 0;
  Lexer* lexer = parser->lexer;

  Token token;
  get_token(lexer, &token);
  assert(token.kind == TK_IF);

  ASTNode* if_node = newNode();

  *if_node = (ASTNode) {
      .kind     = NK_IF,
      .type     = {.tag = NONTYPED_T},
      .offset   = token.offset,
      .next     = NULL,
      .children = NULL,
  };

  ASTNode** last_node = &if_node->children;
  peek_token(lexer, &token);
  if (token.kind == TK_LEFT_PARENTHESIS) {
    advance_token(lexer);

    status |= parse_expr(parser, 0, last_node);

    peek_token(lexer, &token);
    if (token.kind == TK_RIGHT_PARENTHESIS)
      advance_token(lexer);
    else
      status |= 1;
  } else {
    //? I think its fair to say that no parenthesis => no condition and everything that follows is a body, but whatever
    advance_token(lexer); //! for test with no parenthesis.
    *last_node = make_error_node(&token);
    status |= 1;
  }

  last_node = &((*last_node)->next);
  status |= parse_statement(parser, last_node, is_loop);
  if (!*last_node) //todo
    *last_node = make_error_node(&token);

  peek_token(lexer, &token);
  last_node = &((*last_node)->next);
  if (token.kind == TK_ELSE) {
    advance_token(lexer);
    status |= parse_statement(parser, last_node, is_loop);
    if (!*last_node)
      *last_node = make_error_node(&token);
  }

  *node = if_node;
  return status;
}

static int parse_while(Parser* parser, ASTNode** node) {
  int status   = 0;
  Lexer* lexer = parser->lexer;

  Token token;
  get_token(lexer, &token);
  assert(token.kind == TK_WHILE);

  ASTNode* while_node = newNode();

  *while_node = (ASTNode) {
      .kind     = NK_WHILE,
      .type     = {.tag = NONTYPED_T},
      .offset   = token.offset,
      .next     = NULL,
      .children = NULL,
  };

  ASTNode** cond_node = &while_node->children;
  get_token(lexer, &token);
  if (token.kind == TK_LEFT_PARENTHESIS) {
    status |= parse_expr(parser, 0, cond_node);

    get_token(lexer, &token);
    if (token.kind != TK_RIGHT_PARENTHESIS)
      status |= 1;
  } else {
    *cond_node = make_error_node(&token);
    status |= 1;
  }

  ASTNode** body = &(*cond_node)->next;
  status |= parse_statement(parser, body, true);

  *node = while_node;
  return status;
}

static int parse_block(Parser* parser, ASTNode** node, bool is_loop) {
  int status   = 0;
  Lexer* lexer = parser->lexer;

  Token token;
  get_token(lexer, &token);
  assert(token.kind == TK_BLOCK_START);

  ASTNode* block_node = newNode();

  *block_node = (ASTNode) {
      .kind     = NK_BLOCK,
      .offset   = token.offset,
      .next     = NULL,
      .children = NULL,
  };

  ASTNode** last_statement = &(block_node->children);
  while ((peek_token(lexer, &token), token.kind) != TK_BLOCK_END && token.kind != TK_EOF) {
    status |= parse_statement(parser, last_statement, is_loop);
    if (*last_statement)
      last_statement = &((*last_statement)->next);
  }
  advance_token(lexer);

  *node = block_node;
  return status;
}

static int parse_expr(Parser* parser, bindingPower min_bp, ASTNode** node) {
  __label__ end;

  int status   = 0;
  Lexer* lexer = parser->lexer;

  Token token;
  peek_token(lexer, &token);

  ASTNode* lhs;
  switch (token.kind) {
    case TK_IDENTIFIER:
      advance_token(lexer);
      lhs = make_identifier_node(&token);
      break;
    case TK_CAST:
      status |= parse_cast(parser, &lhs);
      break;
    case TK_INT_LITERAL:
    case TK_TRUE:
    case TK_FALSE:
    case TK_STR_LITERAL:
      advance_token(lexer);
      lhs = make_literal_node(&token);
      break;

    case TK_LEFT_PARENTHESIS:
      advance_token(lexer);
      status |= parse_expr(parser, 0, &lhs);
      peek_token(lexer, &token);
      if (token.kind != TK_RIGHT_PARENTHESIS) {
        status |= 1;
        lhs = make_error_node(&token);
      } else {
        advance_token(lexer);
      }
      break;

    case TK_OP_MINUS:
    case TK_OP_NOT:
      bindingPower r_bp = 100; //TODO(self): actual binding power for prefix operators (and use OperatorKind!)
      ASTNode* rhs;
      advance_token(lexer);
      lhs = make_unary_operator_node(&token);
      status |= parse_expr(parser, r_bp, &rhs);
      lhs->children = rhs;
      break;

    default:
      status |= 1;
      *node = make_error_node(&token);
      return status;
  }

  while (true) {
    peek_token(lexer, &token);
    bool is_postfix = false;
    OperatorKind op;
    switch (token.kind) {
      case TK_COMMA:
      case TK_RIGHT_PARENTHESIS:
      case TK_EOS:
      case TK_EOF:
        goto end; // breaks the cycle

      case TK_OP_PLUS:
        op = ADD;
        break;
      case TK_OP_MINUS:
        op = SUBTRACT;
        break;
      case TK_OP_ASTERISK:
        op = MULTIPLY;
        break;
      case TK_OP_SLASH:
        op = DIVIDE;
        break;
      case TK_OP_ASSIGN:
        op = ASSIGN;
        break;
      case TK_OP_EQ:
        op = EQ;
        break;
      case TK_OP_NE:
        op = NE;
        break;
      case TK_OP_LT:
        op = LT;
        break;
      case TK_OP_GT:
        op = GT;
        break;
      case TK_OP_LE:
        op = LE;
        break;
      case TK_OP_GE:
        op = GE;
        break;
      case TK_OP_AND:
        op = AND;
        break;
      case TK_OP_OR:
        op = OR;
        break;

      case TK_LEFT_PARENTHESIS:
        op         = CALL;
        is_postfix = true;
        break;

      default:
        status |= 1;
        *node = make_error_node(&token);
        return status;
    }

    // postfix block goes here
    if (is_postfix) {
      assert(op == CALL);
      if (200 < min_bp) //TODO(self): make it use actual binding power, ffs
        break;
      advance_token(lexer);

      ASTNode* res = newNode();

      *res = (ASTNode) {
          .kind     = NK_CALL,
          .offset   = token.offset,
          .children = lhs,
          .next     = NULL,
      };

      ASTNode** last_statement = &lhs->next;
      peek_token(lexer, &token);
      if (token.kind != TK_RIGHT_PARENTHESIS) {
        while (true) {
          status |= parse_expr(parser, 0, last_statement);
          last_statement = &(*last_statement)->next;
          peek_token(lexer, &token);
          if (token.kind == TK_COMMA) {
            advance_token(lexer);
            continue;
          }
          if (token.kind == TK_RIGHT_PARENTHESIS || token.kind == TK_EOF) {
            break;
          }
          status |= 1;
          *last_statement = make_error_node(&token); //todo: unexpected token error
          last_statement  = &(*last_statement)->next;
          advance_token(lexer);
        }
        if (token.kind == TK_EOF) {
          status |= 1;
          continue;
        }
      }
      assert(token.kind == TK_RIGHT_PARENTHESIS);
      advance_token(lexer);

      lhs = res;
      continue;
    }

    ASTNode* res = make_binary_operator_node(&token, op);
    BPPair bp    = infix_binding_power(op);
    if (bp.lbp < min_bp)
      break;
    advance_token(lexer);

    ASTNode* rhs;
    status |= parse_expr(parser, bp.rbp, &rhs);
    res->children = lhs;
    lhs->next     = rhs;

    lhs = res;
    // continue;
  }

end:

  *node = lhs;
  return status;
}

static int parse_statement(Parser* parser, ASTNode** node, bool is_loop) {
  int status   = 0;
  Lexer* lexer = parser->lexer;

  Token token;
  peek_token(lexer, &token);
  switch (token.kind) {
    case TK_ERROR:
    case TK_EOF:
    case TK_EOS:
      advance_token(lexer); //todo: NOP node
      return status;

    case TK_VAL:
    case TK_VAR:
      status |= parse_decl(parser, node);
      break;

    case TK_RETURN:
      status |= parse_return(parser, node);
      break;

    case TK_IF:
      status |= parse_if(parser, node, is_loop);
      return status; // no ; needed
    case TK_WHILE:
      status |= parse_while(parser, node);
      return status; // no ; needed
    case TK_BREAK:
      *node = make_break_node(&token);
      advance_token(lexer);
      break;
    case TK_CONTINUE:
      *node = make_continue_node(&token);
      advance_token(lexer);
      break;
    case TK_BLOCK_START:
      status = parse_block(parser, node, is_loop);
      return status;

    case TK_RIGHT_PARENTHESIS:
    case TK_LEFT_PARENTHESIS:
    case TK_INT_LITERAL:
    case TK_OP_MINUS:
    case TK_IDENTIFIER:
    case TK_OP_NOT:
    case TK_TRUE:
    case TK_FALSE:
    case TK_STR_LITERAL:
    case TK_CAST:
      status |= parse_expr(parser, 0, node);
      break;

    case TK_NIL:
    case TK_OP_ASTERISK:
    case TK_OP_SLASH:
    case TK_OP_PLUS:
    case TK_OP_ASSIGN:
    case TK_ELSE:
    case TK_OP_EQ:
    case TK_OP_NE:
    case TK_OP_LT:
    case TK_OP_GT:
    case TK_OP_LE:
    case TK_OP_GE:
    case TK_OP_AND:
    case TK_OP_OR:
    case TK_BLOCK_END:
    case TK_COMMA:
    case TK_EXTERN:
    case TK_DEF:

    case TK_COLON:
    case TK_INT8:
    case TK_INT16:
    case TK_INT32:
    case TK_INT64:
    case TK_BOOL:
    case TK_STRING:
    case TK_VOID:
      status |= 1;
      advance_token(lexer);
      *node = make_error_node(&token);
      return status;
  }
  // ensure ;
  peek_token(lexer, &token);
  if (token.kind != TK_EOS) {
    status |= 1;

    //? maybe add skip to the end of the line?
    // skip to end of statement, block or file whichever is nearer
    while (token.kind != TK_EOS && token.kind != TK_BLOCK_END && token.kind != TK_EOF) {
      advance_token(lexer);
      peek_token(lexer, &token);
    }
    if (token.kind == TK_EOS)
      advance_token(lexer);
  } else {
    advance_token(lexer);
  }

  return status;
}

static inline int parse_arg(Parser* parser, ASTNode** node) {
  int status   = 0;
  Lexer* lexer = parser->lexer;

  Token token;
  peek_token(lexer, &token);
  if (token.kind == TK_IDENTIFIER) {
    ASTNode* param_node = newNode();

    *param_node = (ASTNode) {
        .kind               = NK_DECLARE,
        .type               = {.tag = NONTYPED_T},
        .offset             = token.offset,
        .next               = NULL,
        .children           = NULL,
        .data.asDeclaration = {.type = DT_PARAM},
    };

    param_node->children = make_identifier_node(&token);
    *node                = param_node;
    advance_token(lexer);
    peek_token(lexer, &token);

    if (token.kind == TK_COLON) {
      advance_token(lexer);
      status |= parse_type(parser, &param_node->children->type);
    } else {
      param_node->children->type = (Type) {.tag = ERROR_T};
      status |= 1;
    }

  } else {
    *node = make_error_node(&token);
    status |= 1;
  }
  return status;
}

// processes only prototype, doesn't ensure semi at the end
static int parse_function_decl(Parser* parser, ASTNode** node) {
  int status   = 0;
  Lexer* lexer = parser->lexer;

  Token token;
  get_token(lexer, &token);
  assert(token.kind == TK_DEF || token.kind == TK_EXTERN);
  size_t start_offset = token.offset;

  bool is_extern = false;
  if (token.kind == TK_EXTERN) {
    is_extern = true;
    get_token(lexer, &token);
  }

  if (token.kind != TK_DEF) {
    *node = make_error_node(&token);
    return 1;
  }

  ASTNode* fdecl_node = newNode();

  *fdecl_node = (ASTNode) {
      .kind                          = NK_FUNC_DECL,
      .type                          = {.tag = VOID_T},
      .offset                        = start_offset,
      .next                          = NULL,
      .children                      = NULL,
      .data.asFunctionDecl.is_extern = is_extern,
  };

  get_token(lexer, &token);
  if (token.kind == TK_IDENTIFIER) {
    fdecl_node->children = make_identifier_node(&token);
  } else {
    fdecl_node->children = make_error_node(&token);
  }

  peek_token(lexer, &token);
  if (token.kind != TK_LEFT_PARENTHESIS) {
    status |= 1;
  }
  advance_token(lexer);

  ASTNode** last_statement = &fdecl_node->children->next;
  peek_token(lexer, &token);
  if (token.kind != TK_RIGHT_PARENTHESIS) {
    while (true) {
      status |= parse_arg(parser, last_statement);
      last_statement = &(*last_statement)->next;
      peek_token(lexer, &token);

      if (token.kind == TK_COMMA) {
        advance_token(lexer);
        peek_token(lexer, &token);
      } else if (token.kind == TK_RIGHT_PARENTHESIS) {
        break;
      } else {
        status |= 1;
        break;
      }
    }
  }

  advance_token(lexer);

  peek_token(lexer, &token);
  if (token.kind == TK_COLON) {
    advance_token(lexer);
    status |= parse_type(parser, &fdecl_node->type);
  } else {
    fdecl_node->type = (Type) {.tag = ERROR_T};
  }

  *node = fdecl_node;
  return status;
}

static int parse_function(Parser* parser, ASTNode** node) {
  int status   = 0;
  Lexer* lexer = parser->lexer;
  ASTNode* fdecl_node;

  status |= parse_function_decl(parser, &fdecl_node);

  Token token;
  peek_token(lexer, &token);
  if (token.kind == TK_EOS) {
    advance_token(lexer);
    *node = fdecl_node;
    return status;
  }

  ASTNode* fdef_node = newNode();

  *fdef_node = (ASTNode) {
      .kind     = NK_FUNC_DEF,
      .type     = fdecl_node->type,
      .offset   = fdecl_node->offset,
      .children = fdecl_node,
      .next     = NULL,
  };

  status |= parse_statement(parser, &fdecl_node->next, false);

  *node = fdef_node;
  return status;
}

static int parse_type(Parser* parser, Type* type) {
  int status = 0;
  Token token;

  peek_token(parser->lexer, &token);

  switch (token.kind) {
    case TK_INT8:
      *type = (Type) {.tag = INT8_T};
      break;

    case TK_INT16:
      *type = (Type) {.tag = INT16_T};
      break;
    case TK_INT32:
      *type = (Type) {.tag = INT32_T};
      break;

    case TK_INT64:
      *type = (Type) {.tag = INT64_T};
      break;

    case TK_BOOL:
      *type = (Type) {.tag = BOOL_T};
      break;

    case TK_STRING:
      *type = (Type) {.tag = STRING_T};
      break;

    case TK_VOID:
      *type = (Type) {.tag = VOID_T};
      break;

    default:
      *type = (Type) {.tag = ERROR_T};
      return status | 1;
  }

  advance_token(parser->lexer);
  return status;
}

static int parse_cast(Parser* parser, ASTNode** node) {
  int status   = 0;
  Lexer* lexer = parser->lexer;

  Token token;
  get_token(lexer, &token);
  assert(token.kind == TK_CAST);

  size_t offset = token.offset;
  ASTNode* cast = newNode();

  *cast = (ASTNode) {
      .kind     = NK_CAST,
      .type     = {.tag = ERROR_T},
      .offset   = token.offset,
      .next     = NULL,
      .children = NULL,
  };


  peek_token(lexer, &token);
  if (token.kind != TK_OP_LT) {
    status |= 1;
    offset = token.offset;
  } else
    advance_token(lexer);
  Type type;
  status |= parse_type(parser, &type);
  cast->type = type;

  peek_token(lexer, &token);
  if (token.kind != TK_OP_GT) {
    status |= 1;
    offset = token.offset;
  } else
    advance_token(lexer);


  peek_token(lexer, &token);
  if (token.kind != TK_LEFT_PARENTHESIS) {
    status |= 1;
    offset = token.offset;
  } else
    advance_token(lexer);

  status |= parse_expr(parser, 0, &cast->children);

  peek_token(lexer, &token);
  if (token.kind != TK_RIGHT_PARENTHESIS) {
    status |= 1;
    offset = token.offset;
  } else
    advance_token(lexer);

  if (status) {
    if (cast->children)
      free(cast->children);
    cast->children         = make_error_node(&token);
    cast->children->offset = offset;
  }

  *node = cast;
  return status;
}

// Creating various nodes

static inline ASTNode* new_program(size_t offset, const char* filename) {
  ASTNode* node = (ASTNode*) smalloc(sizeof(ASTNode));

  *node = (ASTNode) {
      .kind           = NK_PROGRAM,
      .type           = {.tag = NONTYPED_T},
      .offset         = offset,
      .children       = NULL,
      .next           = NULL,
      .data.asProgram = {.filename = filename},
  };

  return node;
}

static ASTNode* make_error_node(const Token* token) {
  ASTNode* err_node = newNode();

  *err_node = (ASTNode) {
      .kind     = NK_ERROR,
      .type     = {.tag = ERROR_T},
      .offset   = token->offset,
      .next     = NULL,
      .children = NULL,
  };

  return err_node;
}

static inline ASTNode* make_identifier_node(const Token* token) {
  ASTNode* node = newNode();

  *node = (ASTNode) {
      .kind               = NK_IDENTIFIER,
      .type               = {.tag = ERROR_T},
      .offset             = token->offset,
      .next               = NULL,
      .children           = NULL,
      .data.asIndentifier = {.name = token->data.str},
  };

  return node;
}

static inline ASTNode* make_literal_node(const Token* token) {
  ASTNode* node = newNode();

  switch (token->kind) {
    case TK_INT_LITERAL:
      *node = (ASTNode) {
          .kind              = NK_INT_LITERAL,
          .type              = {.tag = ANYINT_T},
          .offset            = token->offset,
          .next              = NULL,
          .children          = NULL,
          .data.asIntLiteral = {.value = token->data.value},
      };
      break;
    case TK_TRUE:
    case TK_FALSE:
      *node = (ASTNode) {
          .kind               = NK_BOOL_LITERAL,
          .type               = {.tag = BOOL_T},
          .offset             = token->offset,
          .next               = NULL,
          .children           = NULL,
          .data.asBoolLiteral = {.value = token->kind == TK_TRUE},
      };
      break;
    case TK_STR_LITERAL:
      *node = (ASTNode) {
          .kind                     = NK_STRING_LITERAL,
          .type                     = {.tag = STRING_T},
          .offset                   = token->offset,
          .next                     = NULL,
          .children                 = NULL,
          .data.asStringLiteralData = {.str = token->data.str},
      };
      break;
    default:
      assert(false);
      __builtin_unreachable();
      break;
  }

  return node;
}

static inline ASTNode* make_unary_operator_node(const Token* token) {
  ASTNode* node = newNode();

  *node = (ASTNode) {
      .kind                 = NK_UNARY_OP,
      .type                 = {.tag = NIL_T},
      .offset               = token->offset,
      .next                 = NULL,
      .children             = NULL,
      .data.asUnaryOperator = {.kind = token->kind == TK_OP_MINUS ? UOK_NEG : UOK_NOT}};

  return node;
}

static inline ASTNode* make_binary_operator_node(const Token* token, OperatorKind op) {
  ASTNode* node = newNode();

  *node = (ASTNode) {
      .kind                  = NK_BINARY_OP,
      .type                  = {.tag = NIL_T},
      .offset                = token->offset,
      .next                  = NULL,
      .children              = NULL,
      .data.asBinaryOperator = {.kind = operatorToASTKind[op].binary},
  };

  return node;
}

static inline ASTNode* make_break_node(const Token* token) {
  ASTNode* node = newNode();

  *node = (ASTNode) {
      .kind     = NK_BREAK,
      .type     = {.tag = NONTYPED_T},
      .offset   = token->offset,
      .next     = NULL,
      .children = NULL,
  };

  return node;
}

static inline ASTNode* make_continue_node(const Token* token) {
  ASTNode* node = newNode();

  *node = (ASTNode) {
      .kind     = NK_CONTINUE,
      .type     = {.tag = NONTYPED_T},
      .offset   = token->offset,
      .next     = NULL,
      .children = NULL,
  };

  return node;
}

static inline ASTNode* make_decl_node(const Token* token) {
  ASTNode* node = newNode();

  *node = (ASTNode) {
      .kind               = NK_DECLARE,
      .type               = {.tag = NONTYPED_T},
      .offset             = token->offset,
      .next               = NULL,
      .children           = NULL,
      .data.asDeclaration = {.type = token->kind == TK_VAL ? DT_VAL : DT_VAR},
  };

  return node;
}

// helpers

static inline BPPair infix_binding_power(OperatorKind op) {
  switch (op) {
    case ASSIGN:
      return (BPPair) {2, 1};
    case OR:
      return (BPPair) {3, 4};
    case AND:
      return (BPPair) {5, 6};
    case EQ:
    case NE:
      return (BPPair) {7, 8};
    case LT:
    case GT:
    case LE:
    case GE:
      return (BPPair) {9, 10};
    case ADD:
    case SUBTRACT:
      return (BPPair) {11, 12};
    case MULTIPLY:
    case DIVIDE:
      return (BPPair) {13, 14};
    case NEG:
    case NOT:
    case CALL:
      assert(false); // should be unreachable, but reaching __builtin_unreachable is UB and this is easier to debug;
      break;
  }
}
