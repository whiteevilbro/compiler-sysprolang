#include "sema.h"

#include "hashmap/hashing.h"
#include "hashmap/hashmap.h"
#include "parser.h"
#include "vector/vector.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

HashmapDef(char, ASTNode) ScopeTable;
VecDef(ScopeTable) ScopeStack;

#define current_scope(checker) (vecGetPtr(&(checker)->scopes, vecSize(&(checker)->scopes) - 1))
#define from_current_scope(checker, name) (hashmap_get(current_scope(checker), (name)))

typedef struct {
  ScopeStack scopes;
  bool is_terminated;
  bool in_loop;
  Type return_type;
} Checker;

int check_fdecl(Checker*, ASTNode*);
int check_function(Checker*, ASTNode*);
int check_statement(Checker*, ASTNode*);

static inline int check_return(Checker*, ASTNode*);
static inline int check_block(Checker*, ASTNode*);
static inline int check_decl(Checker*, ASTNode*);
static inline int check_if(Checker*, ASTNode*);
static inline int check_while(Checker*, ASTNode*);
static inline int check_loop_control(Checker*, ASTNode*);
static int check_expr(Checker*, ASTNode*);

static inline int check_call(Checker*, ASTNode*);
static inline int check_ident(Checker*, ASTNode*);
static inline int check_binary_op(Checker*, ASTNode*);
static inline int check_unary_op(Checker*, ASTNode*);
static inline int check_cast(Checker*, ASTNode*);

static ASTNode* from_scope(Checker*, const char*);
static bool same_type(Type, Type);
static void infer_ints(ASTNode*, Type);

int check(Parser* parser) {
  ASTNode* node   = parser->root;
  int status      = 0;
  Checker checker = {.return_type = {ERROR_T}};

  vecZero(&checker.scopes);
  ScopeTable* global = vecGetPtr(&checker.scopes, 0);
  hashmap_init(global, string_hash, string_cmp);


  assert(node->kind == NK_PROGRAM);

  // collecting functions for forward referencing
  node = node->children;
  while (node) {
    if (node->kind == NK_FUNC_DEF || node->kind == NK_FUNC_DECL) {
      if (node)
        status |= check_fdecl(&checker, node);
    } else {
      //todo: log "no top-level statements" error
      status |= 1;
    }
    node = node->next;
  }
  const char* main_name = "main";
  if (hashmap_get(global, main_name) == NULL) {
    status |= 1;
  }

  node = parser->root->children;
  while (node) {
    if (node->kind == NK_FUNC_DEF || node->kind == NK_FUNC_DECL) {
      status |= check_function(&checker, node);
    }
    node = node->next;
  }
  return status;
}

int check_fdecl(Checker* checker, ASTNode* node) {
  assert(node->kind == NK_FUNC_DECL || node->kind == NK_FUNC_DEF);

  int status = 0;

  ASTNode* decl = node;
  if (decl->kind == NK_FUNC_DEF) {
    decl = decl->children;
  }

  ASTNode* name_node = decl->children;
  if (name_node->kind != NK_IDENTIFIER) {
    status |= 1;
    return status;
  }
  const char* name  = name_node->data.asIndentifier.name;
  ScopeTable* scope = current_scope(checker);
  ASTNode* prev     = hashmap_get(scope, name);

  if (prev != NULL) {
    ASTNode* prev_decl = prev;
    if (prev_decl->kind == NK_FUNC_DEF) {
      if (node->kind == NK_FUNC_DEF) {
        status |= 1; // redefinition
        return status;
      }
      prev_decl = prev_decl->children;
    }
    assert(decl->kind == NK_FUNC_DECL);

    ASTNode* pr_last = prev_decl->children;
    ASTNode* c_last  = decl->children;

    while (pr_last && c_last) {
      if (pr_last->kind != c_last->kind) {
        status |= 1;
      } else {
        if (pr_last->kind == NK_IDENTIFIER) {
          status |= strcmp(pr_last->data.asIndentifier.name, pr_last->data.asIndentifier.name);
        }
      }
      pr_last = pr_last->next;
      c_last  = c_last->next;
    }
    if (pr_last || c_last) {
      status |= 1;
    }
    if (status || node->kind == NK_FUNC_DECL)
      return status;
  }
  hashmap_insert(scope, name, decl);
  return status;
}

int check_function(Checker* checker, ASTNode* node) {
  assert(node->kind == NK_FUNC_DECL || node->kind == NK_FUNC_DEF);

  if (node->kind == NK_FUNC_DECL) {
    return 0;
  }

  vecZero(&checker->scopes);
  ScopeTable* func = current_scope(checker);
  hashmap_init(func, string_hash, string_cmp);

  ASTNode* fdecl = node->children;
  ASTNode* fname = fdecl->children;
  ASTNode* arg   = fname->next;
  while (arg) {
    if (arg->kind == NK_DECLARE && arg->data.asDeclaration.type == DT_PARAM) {
      if (arg->children && arg->children->kind == NK_IDENTIFIER) {
        hashmap_insert(func, arg->children->data.asIndentifier.name, arg);
      }
    }
    arg = arg->next;
  }
  ASTNode* body = fdecl->next;

  checker->is_terminated = false;
  checker->return_type   = fdecl->type;
  int status             = check_statement(checker, body);
  vecPop(&checker->scopes);
  if (!checker->is_terminated && checker->return_type.tag != VOID_T) {
    //todo log no return
    status |= 1;
  }
  if (!checker->is_terminated && checker->return_type.tag == VOID_T) {
    node->data.asFunctionDef.imp_ret = true;
  }

  return status;
}

int check_statement(Checker* checker, ASTNode* node) {
  int status = 0;

  switch (node->kind) {
    case NK_RETURN:
      return check_return(checker, node);
    case NK_DECLARE:
      return check_decl(checker, node);
    case NK_IF:
      return check_if(checker, node);
    case NK_WHILE:
      return check_while(checker, node);
    case NK_BREAK:
    case NK_CONTINUE:
      return check_loop_control(checker, node);
    case NK_BLOCK:
      return check_block(checker, node);
    case NK_CALL:
    case NK_INT_LITERAL:
    case NK_BOOL_LITERAL:
    case NK_IDENTIFIER:
    case NK_BINARY_OP:
    case NK_UNARY_OP:
      return check_expr(checker, node);

    case NK_NIL:
    case NK_PROGRAM:
    case NK_FUNC_DECL:
    case NK_FUNC_DEF:
    default:
      status |= 1;
      [[fallthrough]];
    case NK_ERROR:
      break;
  }
  return status;
}

static inline int check_return(Checker* checker, ASTNode* node) {
  assert(node->kind == NK_RETURN);
  int status = 0;

  if (node->children)
    status |= check_expr(checker, node->children);
  checker->is_terminated |= true;
  if (checker->return_type.tag != VOID_T) {
    if (!node->children || !same_type(checker->return_type, node->children->type)) {
      status |= 1;
    }
  } else {
    if (node->children)
      status |= 1;
  }
  if (node->children && node->children->type.tag == ANYINT_T) {
    infer_ints(node->children, checker->return_type);
  }

  return status;
}

static inline int check_decl(Checker* checker, ASTNode* node) {
  assert(node->kind == NK_DECLARE);

  int status = 0;

  ASTNode* name_node = node->children;
  if (name_node->kind != NK_IDENTIFIER) {
    status |= 1;
    //todo log expected identifier
    return status;
  }

  ScopeTable* scope  = current_scope(checker);
  const char* name   = name_node->data.asIndentifier.name;
  ASTNode* prev_decl = hashmap_get(scope, name);
  if (prev_decl) {
    //todo log redefinition
    status |= 1;
  } else {
    hashmap_insert(scope, name, node);
  }

  ASTNode* init = name_node->next;
  status |= check_expr(checker, init);

  if (!same_type(name_node->type, init->type)) {
    status |= 1;
  }
  if (same_type(name_node->type, (Type) {.tag = VOID_T})) {
    status |= 1;
  }

  if (init->type.tag == ANYINT_T) {
    infer_ints(init, name_node->type);
  }

  return status;
}

static inline int check_if(Checker* checker, ASTNode* node) {
  assert(node->kind == NK_IF);

  int status    = 0;
  bool prev_ter = checker->is_terminated;

  ASTNode* cond_node = node->children;
  status |= check_expr(checker, cond_node);

  ASTNode* true_branch   = cond_node->next;
  checker->is_terminated = false;
  status |= check_statement(checker, true_branch);
  bool true_term = checker->is_terminated;

  ASTNode* false_branch = true_branch->next;
  if (false_branch) {
    checker->is_terminated = false;
    status |= check_statement(checker, false_branch);

    bool false_term        = checker->is_terminated;
    checker->is_terminated = prev_ter || (true_term && false_term);
  } else {
    checker->is_terminated = prev_ter;
  }
  node->data.asBranchData.is_terminal = checker->is_terminated;
  return status;
}

static inline int check_while(Checker* checker, ASTNode* node) {
  assert(node->kind == NK_WHILE);
  int status = 0;

  ASTNode* cond = node->children;
  status |= check_expr(checker, cond);

  ASTNode* body    = cond->next;
  bool prev_ter    = checker->is_terminated;
  bool prev_loop   = checker->in_loop;
  checker->in_loop = true;
  status |= check_statement(checker, body);
  checker->in_loop = prev_loop;

  checker->is_terminated              = prev_ter;
  node->data.asBranchData.is_terminal = checker->is_terminated;

  return status;
}

static inline int check_loop_control(Checker* checker, ASTNode* node) {
  assert(node->kind == NK_BREAK || node->kind == NK_CONTINUE);

  if (!checker->in_loop) {
    //todo log break\cont outside of loop
    return 1;
  }
  return 0;
}

static inline int check_block(Checker* checker, ASTNode* node) {
  assert(node->kind == NK_BLOCK);

  int status    = 0;
  //todo make a new scope, ig
  //todo make REAL scope search
  ASTNode* body = node->children;
  while (body) {
    status |= check_statement(checker, body);
    body = body->next;
  }

  return status;
}

static inline int check_call(Checker* checker, ASTNode* node) {
  assert(node->kind == NK_CALL);

  int status = 0;
  node->type = (Type) {.tag = ERROR_T};

  // ScopeTable* global = vecGetPtr(&(checker)->scopes, 0);
  ASTNode* name_node = node->children;

  if (name_node->kind != NK_IDENTIFIER) {
    return 1;
  }
  const char* name = name_node->data.asIndentifier.name;
  ASTNode* fdecl   = from_scope(checker, name);

  if (!fdecl) {
    //todo log undefined func
    return 1;
  }

  ASTNode* param;
  if (fdecl->kind == NK_FUNC_DECL)
    param = fdecl->children->next;
  else if (fdecl->kind == NK_FUNC_DEF)
    param = fdecl->children->children->next;
  else {
    // todo not a callable
    return 1;
  }

  node->type = fdecl->type;

  ASTNode* arg = name_node->next;

  while (param && arg) {
    status |= check_expr(checker, arg);

    status |= !same_type(param->children->type, arg->type);
    if (!status && arg->type.tag == ANYINT_T) {
      infer_ints(arg, param->children->type);
    }

    param = param->next;
    arg   = arg->next;
  }
  if (param) {
    //todo log too few arguments
    return 1;
  }
  if (arg) {
    //todo log too many arguments
    return 1;
  }

  return status;
}

static inline int check_ident(Checker* checker, ASTNode* node) {
  assert(node->kind == NK_IDENTIFIER);

  int status = 0;

  const char* name = node->data.asIndentifier.name;
  ASTNode* decl    = from_scope(checker, name);
  node->type       = (Type) {.tag = ERROR_T};

  if (!decl) {
    //todo log undefined identifier
    return 1;
  }

  if (decl->kind != NK_DECLARE) {
    //todo log not a variable
    return 1;
  }

  ASTNode* ident = decl->children;
  node->type     = ident->type;

  return status;
}

static inline int check_binary_op(Checker* checker, ASTNode* node) {
  assert(node->kind == NK_BINARY_OP);

  int status   = 0;
  ASTNode* lhs = node->children;
  ASTNode* rhs = lhs->next;

  if (node->data.asBinaryOperator.kind == BOK_ASSIGN) {
    if (lhs->kind != NK_IDENTIFIER || check_ident(checker, lhs)) {
      //todo non-assignable
      return 1;
    }

    ASTNode* decl = from_scope(checker, lhs->data.asIndentifier.name);
    if (decl->data.asDeclaration.type == DT_VAL || decl->data.asDeclaration.type == DT_PARAM) {
      //todo val assignment
      return 1;
    }

    status |= check_expr(checker, rhs);

    status |= !same_type(lhs->type, rhs->type);
    node->type = lhs->type;

    return status;
  }


  status |= check_expr(checker, lhs);
  status |= check_expr(checker, rhs);

  status |= !same_type(lhs->type, rhs->type);

  if (node->data.asBinaryOperator.kind == BOK_AND || node->data.asBinaryOperator.kind == BOK_OR) {
    status |= !same_type(lhs->type, (Type) {.tag = BOOL_T});
  }

  enum BinaryOperatorKind bok = node->data.asBinaryOperator.kind;
  if (bok == BOK_EQ || bok == BOK_LT || bok == BOK_LE || bok == BOK_GT || bok == BOK_GE || bok == BOK_NE) {
    node->type = (Type) {.tag = BOOL_T};
  } else
    node->type = lhs->type;

  return status;
}

static inline int check_unary_op(Checker* checker, ASTNode* node) {
  assert(node->kind == NK_UNARY_OP);
  ASTNode* rhs = node->children;
  int status   = check_expr(checker, rhs);
  if (node->data.asUnaryOperator.kind == UOK_NOT) {
    status |= !same_type(rhs->type, (Type) {.tag = BOOL_T});
  }
  node->type = rhs->type;

  return status;
}

static int check_expr(Checker* checker, ASTNode* node) {
  if (!node) {
    return 1;
  }

  int status = 0;

  switch (node->kind) {
    case NK_CALL:
      return check_call(checker, node);
    case NK_IDENTIFIER:
      return check_ident(checker, node);
    case NK_BINARY_OP:
      return check_binary_op(checker, node);
    case NK_UNARY_OP:
      return check_unary_op(checker, node);
    case NK_CAST:
      return check_cast(checker, node);

    case NK_INT_LITERAL:
    case NK_BOOL_LITERAL:
    case NK_STRING_LITERAL:
      break;

    default:
      return 1;
  }

  return status;
}

static ASTNode* from_scope(Checker* checker, const char* name) {
  ScopeStack* stack = &checker->scopes;

  size_t size = vecSize(stack);
  for (size_t i = 1; i <= size; i++) {
    ScopeTable* current = vecGetPtr(stack, size - i);
    ASTNode* node       = hashmap_get(current, name);
    if (node)
      return node;
  }
  return NULL;
}

static bool same_type(Type lhs, Type rhs) {
  return lhs.tag == rhs.tag || ((lhs.tag == INT8_T || lhs.tag == INT16_T || lhs.tag == INT32_T || lhs.tag == INT64_T) && rhs.tag == ANYINT_T);
}

static void infer_ints(ASTNode* node, Type type) {
  if (!node)
    return;
  if (node->type.tag != ANYINT_T)
    return;

  node->type    = type;
  ASTNode* last = node->children;
  do {
    infer_ints(last, type);
  } while (last && (last = last->next));

  return;
}

static inline int check_cast(Checker* checker, ASTNode* node) {
  int status = check_expr(checker, node->children);

  enum TypeKind cast_from = node->children->type.tag;
  enum TypeKind cast_to   = node->type.tag;

  bool from_int = cast_from == BOOL_T || cast_from == INT8_T || cast_from == INT16_T || cast_from == INT32_T || cast_from == INT64_T || cast_from == ANYINT_T;
  bool to_int   = cast_to == BOOL_T || cast_to == INT8_T || cast_to == INT16_T || cast_to == INT32_T || cast_to == INT64_T || cast_to == ANYINT_T;

  assert(cast_to != ANYINT_T);

  if (to_int ^ from_int)
    return status | 1;

  if (cast_from == VOID_T || cast_to == VOID_T) {
    return status | 1;
  }

  if (to_int && cast_from == ANYINT_T) {
    infer_ints(node->children, node->type);
  }
  // todo forbid string to aggregate or smth
  return status;
}
