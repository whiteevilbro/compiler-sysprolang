#include "codegen.h"

#include "hashmap/hashing.h"
#include "hashmap/hashmap.h"
#include "memory/managment.h"
#include "parser.h"
#include "vector/vector.h"

#include <alloca.h>
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIZE_T_MAX_DIGITS 19

typedef struct {
  const char* ir_name;
  const char* ir_type;
  ASTNode* decl;
  size_t uses;
} IdentifierMeta;

const char* ir_types[] = {
    [BOOL_T]   = "i1",
    [INT8_T]   = "i8",
    [INT16_T]  = "i16",
    [INT32_T]  = "i32",
    [INT64_T]  = "i64",
    [STRING_T] = "ptr", //?
    [VOID_T]   = "void",
    [ANYINT_T] = "i64",
    [ERROR_T]  = "error",
    [NIL_T]    = "nil",
};

HashmapDef(char, IdentifierMeta) MetaTable;
VecDef(MetaTable) MetaStack;

VecDef(const char*) StringVec;
VecDef(Type) TypeVec;

StringVec strings = {};

#define current_table(stack) (vecGetPtr((stack), vecSize((stack)) - 1))

static inline int generate_statement(FILE*, ASTNode*, MetaStack*, const char*, const char*);
static int generate_return(FILE*, ASTNode*, MetaStack*);
static int generate_declaration(FILE*, ASTNode*, MetaStack*);
static int generate_expression(FILE*, ASTNode*, MetaStack*, const char**);
static inline int generate_function(FILE*, ASTNode*, MetaStack*);
static inline int generate_function_declaration(FILE*, ASTNode*, MetaStack*);

static inline int generate_int_literal(ASTNode*, const char**);
static inline int generate_identifier(FILE*, ASTNode*, MetaStack*, const char**);
static inline int generate_unary(FILE*, ASTNode*, MetaStack*, const char**);
static inline int generate_binary(FILE*, ASTNode*, MetaStack*, const char**);
static inline int generate_assignment(FILE*, ASTNode*, MetaStack*, const char**);
static inline int generate_if(FILE*, ASTNode*, MetaStack*, const char*, const char*); // for now, if is not an expression
static inline int generate_while(FILE*, ASTNode*, MetaStack*);                        // while is not an expression for now too
static inline int generate_branch(FILE*, const char*);
static inline int generate_bool_literal(ASTNode*, const char**);
static inline int generate_block(FILE*, ASTNode*, MetaStack*, const char*, const char*);
static inline int generate_call(FILE*, ASTNode*, MetaStack*, const char**);
static inline int generate_string_literal(FILE*, ASTNode*, const char**);
static inline int generate_cast(FILE*, ASTNode*, MetaStack*, const char**);


static IdentifierMeta* get_meta(const char*, MetaStack*);

int generate_llvm_ir(FILE* file, ASTNode* ast) {
  if (!ast || ast->kind != NK_PROGRAM)
    return -1;

  MetaStack meta_stack = {};
  vecZero(&meta_stack);
  MetaTable* global = current_table(&meta_stack);
  // hashmap_cleanup(&ident_meta);
  hashmap_init(global, string_hash, string_cmp);

  fprintf(file,
          "; ModuleID = 'spl'\n"
          "source_filename = \"%s\"\n"
          "target datalayout = \"e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128\"\n"
          "target triple = \"x86_64-unknown-linux-gnu\"\n"
          "\n"
          "declare i32 @strcmp(ptr, ptr)\n" // im too lazy for proper way rn
          "\n",
          ast->data.asProgram.filename);

  int status     = 0;
  ASTNode** next = &ast->children;
  while (*next) {
    status |= generate_function_declaration(file, *next, &meta_stack);
    next = &((*next)->next);
  }

  next = &ast->children;
  while (*next) {
    status |= generate_function(file, *next, &meta_stack);
    next = &((*next)->next);
  }

  size_t size = vecSize(&strings);
  for (size_t i = 0; i < size; i++) {
    const char* s = *vecGetPtr(&strings, i);
    fputs(s, file);
    free((void*) s);
  }

  return status;
}

static inline int generate_function_declaration(FILE* file, ASTNode* node, MetaStack* meta) {
  assert(node->kind == NK_FUNC_DECL || node->kind == NK_FUNC_DEF);

  if (node->kind == NK_FUNC_DEF) {
    node = node->children;
  }
  assert(node->kind == NK_FUNC_DECL);

  const char* name = node->children->data.asIndentifier.name;
  if (node->data.asFunctionDecl.is_extern) {
    fprintf(file, "declare %s @%s(", ir_types[node->type.tag], name);
    ASTNode* arg = node->children->next;
    while (arg) {
      fprintf(file, "%s", ir_types[arg->children->type.tag]);
      if (arg->next) {
        fputc(',', file);
      }
      arg = arg->next;
    }
    fputs(")\n", file);
  }

  char* ir_name = smalloc(sizeof(char) * (strlen(name) + 2));
  sprintf(ir_name, "@%s", name);
  IdentifierMeta* metadata = (IdentifierMeta*) smalloc(sizeof(IdentifierMeta));
  *metadata                = (IdentifierMeta) {.uses = 0, .ir_name = ir_name, .ir_type = ir_types[node->type.tag], .decl = node};

  MetaTable* current = current_table(meta);
  hashmap_insert(current, name, metadata);

  return 0;
}

static inline int generate_function(FILE* file, ASTNode* node, MetaStack* meta) {
  assert(node->kind == NK_FUNC_DECL || node->kind == NK_FUNC_DEF);

  int status = 0;

  if (node->kind == NK_FUNC_DECL) {
    return status; // bare function prototype, nothing to generate
  }


  assert(node->kind == NK_FUNC_DEF);

  ASTNode* fdecl_node = node->children;

  const char* name = fdecl_node->children->data.asIndentifier.name;
  fprintf(file, "define %s @%s(", ir_types[fdecl_node->type.tag], name);
  ASTNode* arg = fdecl_node->children->next;
  vecZero(meta);
  MetaTable* current = current_table(meta);
  hashmap_init(current, string_hash, string_cmp);

  while (arg) {
    const char* arg_name = arg->children->data.asIndentifier.name;

    fprintf(file, "%s %%%s.p", ir_types[arg->children->type.tag], arg_name);
    if (arg->next) {
      fputc(',', file);
    }
    arg = arg->next;
  }
  fputs(") {\n", file);

  if (!strcmp(name, "main")) {
    fputs("entry:\n", file);
  }

  arg = fdecl_node->children->next;
  while (arg) {
    generate_declaration(file, arg, meta);
    arg = arg->next;
  }

  ASTNode* body = node->children->next;
  status |= generate_statement(file, body, meta, NULL, NULL);

  if (node->data.asFunctionDef.imp_ret) {
    fputs("ret void\n", file);
  }

  fputs("}\n", file);

  return status;
}

static inline int generate_statement(FILE* file, ASTNode* node, MetaStack* meta, const char* enclosing_loop_start, const char* enclosing_loop_end) {
  switch (node->kind) {
    case NK_RETURN:
      return generate_return(file, node, meta);
    case NK_DECLARE:
      return generate_declaration(file, node, meta);
    case NK_INT_LITERAL:
    case NK_IDENTIFIER:
    case NK_BINARY_OP:
    case NK_UNARY_OP:
    case NK_BOOL_LITERAL:
    case NK_CALL:
    case NK_STRING_LITERAL:
    case NK_CAST:
      return generate_expression(file, node, meta, NULL);

    case NK_PROGRAM:
    case NK_NIL:
    case NK_ERROR:
    case NK_FUNC_DECL:
    case NK_FUNC_DEF:
      return -2;
    case NK_IF:
      return generate_if(file, node, meta, enclosing_loop_start, enclosing_loop_end);
    case NK_WHILE:
      return generate_while(file, node, meta);
    case NK_BREAK:
      return generate_branch(file, enclosing_loop_end);
    case NK_CONTINUE:
      return generate_branch(file, enclosing_loop_start);
    case NK_BLOCK:
      return generate_block(file, node, meta, enclosing_loop_start, enclosing_loop_end);
  }
  return 0;
}

static int generate_return(FILE* file, ASTNode* node, MetaStack* meta) {
  const char* result_name = NULL;
  int status              = 0;

  if (node->children) {
    status |= generate_expression(file, node->children, meta, &result_name);
    fprintf(file, "ret %s %s\n", ir_types[node->children->type.tag], result_name);
    free((void*) result_name);
  } else {
    fputs("ret void\n", file);
  }

  return status;
}

static int generate_declaration(FILE* file, ASTNode* node, MetaStack* meta) {
  assert(node->kind == NK_DECLARE);

  ASTNode* ident = node->children;
  ASTNode* init  = node->children->next;

  const char* idname = ident->data.asIndentifier.name;
  size_t name_length = strlen(idname) + 2;
  char* ir_name      = (char*) smalloc((name_length) * sizeof(char));
  snprintf(ir_name, name_length, "%%%s", idname); // just a precaution

  IdentifierMeta* metadata = (IdentifierMeta*) smalloc(sizeof(IdentifierMeta));
  *metadata                = (IdentifierMeta) {.uses = 0, .ir_name = ir_name, .ir_type = ir_types[ident->type.tag], .decl = node};

  MetaTable* current = current_table(meta);
  hashmap_insert(current, idname, metadata);

  fprintf(file, "%s = alloca %s, align 8\n", ir_name, metadata->ir_type);

  const char* init_name = NULL;
  int status            = 0;
  if (node->data.asDeclaration.type == DT_PARAM) {
    init_name = (char*) smalloc(sizeof(char) * (name_length + 2));
    sprintf((char*) init_name, "%s.p", ir_name);
  } else {
    status |= generate_expression(file, init, meta, &init_name);
  }

  fprintf(file, "store %s %s, ptr %s, align 8\n", metadata->ir_type, init_name, ir_name); // kinda collides with generating assignment, but will differ for vals, someday

  free((void*) init_name);

  return status;
}

static int generate_expression(FILE* file, ASTNode* node, MetaStack* meta, const char** result_name) {
  switch (node->kind) {
    case NK_INT_LITERAL:
      return generate_int_literal(node, result_name);
    case NK_IDENTIFIER:
      return generate_identifier(file, node, meta, result_name);
    case NK_BINARY_OP:
      return generate_binary(file, node, meta, result_name);
    case NK_UNARY_OP:
      return generate_unary(file, node, meta, result_name);
    case NK_BOOL_LITERAL:
      return generate_bool_literal(node, result_name);
    case NK_CALL:
      return generate_call(file, node, meta, result_name);
    case NK_CAST:
      return generate_cast(file, node, meta, result_name);
    case NK_STRING_LITERAL:
      return generate_string_literal(file, node, result_name);

    default:
      if (result_name)
        *result_name = NULL;
      return -1;
      break;
  }
  return -2; // should be unreachable
}

static inline int generate_int_literal(ASTNode* node, const char** result_name) {
  assert(node->kind == NK_INT_LITERAL);

  if (result_name) {
    char buf[SIZE_T_MAX_DIGITS + 1];
    snprintf(buf, sizeof(buf) / sizeof(buf[0]), "%ld", node->data.asIntLiteral.value);
    size_t len   = strlen(buf) + 1;
    char* val    = (char*) smalloc(len * sizeof(char));
    *result_name = strcpy(val, buf);
  }

  return 0;
}

static inline int generate_bool_literal(ASTNode* node, const char** result_name) {
  assert(node->kind == NK_BOOL_LITERAL);

  if (result_name) {
    char* val    = (char*) smalloc(2 * sizeof(char));
    val[0]       = node->data.asBoolLiteral.value ? '1' : '0';
    val[1]       = '\0';
    *result_name = val;
  }
  return 0;
}

static inline int generate_identifier(FILE* file, ASTNode* node, MetaStack* meta, const char** result_name) {
  assert(node->kind == NK_IDENTIFIER);

  // there could be val fastpath

  IdentifierMeta* metadata = get_meta((const char*) node->data.asIndentifier.name, meta);

  fprintf(file, "%s.%zu = load %s, ptr %s, align 8\n", metadata->ir_name, ++metadata->uses, metadata->ir_type, metadata->ir_name);

  if (result_name) {
    char buf[SIZE_T_MAX_DIGITS + 1];
    snprintf(buf, sizeof(buf) / sizeof(buf[0]), "%ld", metadata->uses);

    size_t len = strlen(metadata->ir_name) + 1 + strlen(buf) + 1;
    char* name = (char*) smalloc(len * sizeof(char));
    snprintf(name, len, "%s.%zu", metadata->ir_name, metadata->uses);

    *result_name = name;
  }

  return 0;
}

static inline int generate_unary(FILE* file, ASTNode* node, MetaStack* meta, const char** result_name) {
  assert(node->kind == NK_UNARY_OP);

  static size_t counter = 0;

  const char* result = NULL;
  int status         = generate_expression(file, node->children, meta, &result);
  Type type          = node->children->type;

  if (node->data.asUnaryOperator.kind == UOK_NEG)
    fprintf(file, "%%.utmp.%zu = sub %s 0, %s\n", counter, ir_types[type.tag], result);
  else
    fprintf(file, "%%.utmp.%zu = xor %s 1, %s\n", counter, ir_types[type.tag], result);

  free((void*) result);

  if (result_name) {
    char buf[SIZE_T_MAX_DIGITS + 1];
    snprintf(buf, sizeof(buf) / sizeof(buf[0]), "%ld", counter);

    size_t len = sizeof("%.negtmp.") + strlen(buf);
    char* name = (char*) smalloc(len * sizeof(char));
    snprintf(name, len, "%%.utmp.%zu", counter);

    *result_name = name;
  }
  counter++;

  return status;
}

static inline int generate_binary(FILE* file, ASTNode* node, MetaStack* meta, const char** result_name) {
  assert(node->kind == NK_BINARY_OP);

  int status            = 0;
  static size_t counter = 0;

  size_t prev;
  size_t local_counter = counter;
  counter++;

  if (node->data.asBinaryOperator.kind == BOK_ASSIGN)
    return generate_assignment(file, node, meta, result_name);

  const char* cmd    = NULL;
  // bool ext_needed    = false;
  char sc_value      = '\0';
  const char* sc_cmd = NULL;
  switch (node->data.asBinaryOperator.kind) {
    case BOK_ADD:
      cmd = "add";
      break;
    case BOK_SUBTRACT:
      cmd = "sub";
      break;
    case BOK_MULTIPLY:
      cmd = "mul";
      break;
    case BOK_DIVIDE:
      cmd = "sdiv";
      break;
    case BOK_AND:
      cmd      = "and";
      sc_value = '0';
      sc_cmd   = "eq";
      break;
    case BOK_OR:
      cmd      = "or";
      sc_value = '1';
      sc_cmd   = "ne";
      break;
    case BOK_EQ:
      cmd = "icmp eq";
      // ext_needed = true;
      break;
    case BOK_NE:
      cmd = "icmp ne";
      // ext_needed = true;
      break;
    case BOK_LT:
      cmd = "icmp slt";
      // ext_needed = true;
      break;
    case BOK_GT:
      cmd = "icmp sgt";
      // ext_needed = true;
      break;
    case BOK_LE:
      cmd = "icmp sle";
      // ext_needed = true;
      break;
    case BOK_GE:
      cmd = "icmp sge";
      // ext_needed = true;
      break;

    default:
      if (result_name)
        *result_name = NULL;
      return -1;
  }

  ASTNode* lhs = node->children;
  ASTNode* rhs = node->children->next;

  const char* lhs_name = NULL;
  const char* rhs_name = NULL;

  status |= generate_expression(file, lhs, meta, &lhs_name);
  size_t scc = local_counter;
  if (sc_value) {
    fprintf(file, "br label %%.scstart.%zu\n", local_counter);
    fprintf(file, "\n.scstart.%zu:\n", local_counter);
    fprintf(file, "%%.sctmp.%zu = icmp %s i1 0, %s\n", local_counter, sc_cmd, lhs_name);
    fprintf(file, "br i1 %%.sctmp.%zu, label %%.scskip.%zu, label %%.sccont.%zu\n", local_counter, local_counter, local_counter);
    fprintf(file, "\n.sccont.%zu:\n", local_counter);
  }

  status |= generate_expression(file, rhs, meta, &rhs_name);

  if (node->data.asBinaryOperator.kind == BOK_EQ && node->children->type.tag == STRING_T) {
    fprintf(file, "%%.strcmptmp.%zu = call i32 @strcmp(ptr %s, ptr %s)\n", local_counter, lhs_name, rhs_name);
    fprintf(file, "%%.tmp.%zu = icmp eq i32 %%.strcmptmp.%zu, 0", local_counter, local_counter);
  } else
    fprintf(file, "%%.tmp.%zu = %s %s %s, %s\n", local_counter, cmd, ir_types[lhs->type.tag], lhs_name, rhs_name);
  // if (ext_needed) {
  //   prev          = local_counter;
  //   local_counter = counter++;
  //   fprintf(file, "%%.tmp.%zu = zext i1 %%.tmp.%zu to i64\n", local_counter, prev);
  // }

  if (sc_value) {
    fprintf(file, "br label %%.scskip.%zu\n", scc);
    fprintf(file, "\n.scskip.%zu:\n", scc);

    prev          = local_counter;
    local_counter = counter++;
    fprintf(file, "%%.tmp.%zu = phi i1 [%c, %%.scstart.%zu], [%%.tmp.%zu, %%.sccont.%zu]\n", local_counter, sc_value, scc, prev, scc);
  }

  free((void*) lhs_name);
  free((void*) rhs_name);

  if (result_name) {
    char buf[SIZE_T_MAX_DIGITS + 1];
    snprintf(buf, sizeof(buf) / sizeof(buf[0]), "%ld", local_counter);

    size_t len = sizeof("%.tmp.") + strlen(buf);
    char* name = (char*) smalloc(len * sizeof(char));
    snprintf(name, len, "%%.tmp.%zu", local_counter);

    *result_name = name;
  }

  local_counter++;

  return status;
}

static inline int generate_assignment(FILE* file, ASTNode* node, MetaStack* meta, const char** result_name) {
  assert(node->kind == NK_BINARY_OP && node->data.asBinaryOperator.kind == BOK_ASSIGN);

  ASTNode* lhs = node->children;
  ASTNode* rhs = node->children->next;

  assert(lhs->kind == NK_IDENTIFIER);

  IdentifierMeta* metadata = get_meta((const char*) lhs->data.asIndentifier.name, meta);

  const char* rhs_name = NULL;
  int status           = generate_expression(file, rhs, meta, &rhs_name);

  fprintf(file, "store %s %s, ptr %s, align 8\n", metadata->ir_type, rhs_name, metadata->ir_name);

  if (result_name)
    *result_name = rhs_name;
  else
    free((void*) rhs_name);

  return status;
}

static inline int generate_if(FILE* file, ASTNode* node, MetaStack* meta, const char* enclosing_loop_start, const char* enclosing_loop_end) {
  assert(node->kind == NK_IF);

  static size_t counter = 0;
  int status            = 0;

  ASTNode* cond    = node->children;
  ASTNode* iftrue  = cond->next;
  ASTNode* iffalse = iftrue->next;

  bool is_terminal = node->data.asBranchData.is_terminal;

  size_t local_counter = counter;
  counter++;

  const char* cond_name = NULL;
  status |= generate_expression(file, cond, meta, &cond_name);

  fprintf(file, "%%.iftmp.%zu = icmp ne %s 0, %s\n", local_counter, ir_types[cond->type.tag], cond_name);
  fprintf(file, "br i1 %%.iftmp.%zu, label %%.iftrue.%zu, label %%.if%s.%zu\n", local_counter, local_counter, iffalse ? "false" : "end", local_counter);
  fprintf(file, "\n.iftrue.%zu:\n", local_counter);

  status |= generate_statement(file, iftrue, meta, enclosing_loop_start, enclosing_loop_end);
  if (!is_terminal)
    fprintf(file, "br label %%.ifend.%zu\n", local_counter);


  if (iffalse) {
    fprintf(file, "\n.iffalse.%zu:\n", local_counter);
    status |= generate_statement(file, iffalse, meta, enclosing_loop_start, enclosing_loop_end);
    if (!is_terminal)
      fprintf(file, "br label %%.ifend.%zu\n", local_counter);
  }

  if (!is_terminal)
    fprintf(file, "\n.ifend.%zu:\n", local_counter);

  return status;
}

static inline int generate_while(FILE* file, ASTNode* node, MetaStack* meta) {
  assert(node->kind == NK_WHILE);

  static size_t counter = 0;
  int status            = 0;

  size_t local_counter = counter;
  counter++;

  ASTNode* cond = node->children;
  ASTNode* body = cond->next;

  char cond_label[SIZE_T_MAX_DIGITS + sizeof(".whilecond.")];
  char body_label[SIZE_T_MAX_DIGITS + sizeof(".whilebody.")];
  char end_label[SIZE_T_MAX_DIGITS + sizeof(".whileend.")];
  snprintf(cond_label, sizeof(body_label) / sizeof(char), ".whilecond.%zu", local_counter);
  snprintf(body_label, sizeof(body_label) / sizeof(char), ".whilebody.%zu", local_counter);
  snprintf(end_label, sizeof(end_label) / sizeof(char), ".whileend.%zu", local_counter);

  generate_branch(file, cond_label);
  fprintf(file, "\n%s:\n", cond_label);

  const char* cond_name = NULL;
  status |= generate_expression(file, cond, meta, &cond_name);

  fprintf(file, "%%.whiletmp.%zu = icmp ne i64 0, %s\n", local_counter, cond_name);
  fprintf(file, "br i1 %%.whiletmp.%zu, label %%%s, label %%%s\n", local_counter, body_label, end_label);

  fprintf(file, "\n%s:\n", body_label);
  status |= generate_statement(file, body, meta, cond_label, end_label);
  generate_branch(file, cond_label);

  fprintf(file, "\n%s:\n", end_label);

  return status;
}

static inline int generate_block(FILE* file, ASTNode* node, MetaStack* meta, const char* enclosing_loop_start, const char* enclosing_loop_end) {
  assert(node->kind == NK_BLOCK);

  int status     = 0;
  ASTNode** next = &node->children;
  while (*next) {
    status |= generate_statement(file, *next, meta, enclosing_loop_start, enclosing_loop_end);
    next = &((*next)->next);
  }

  return status;
}

static inline int generate_branch(FILE* file, const char* dest) {
  fprintf(file, "br label %%%s\n", dest);
  return 0;
}

static inline int generate_call(FILE* file, ASTNode* node, MetaStack* meta, const char** result_name) {
  assert(node->kind == NK_CALL);

  int status = 0;

  const char* fname = node->children->data.asIndentifier.name;
  ASTNode* param    = node->children->next;

  IdentifierMeta* metadata = get_meta(fname, meta);
  assert(metadata);

  StringVec args = {};
  TypeVec argtp  = {};
  while (param) {
    const char* res = NULL;
    status |= generate_expression(file, param, meta, &res);
    vecPush(&args, res);
    vecPush(&argtp, param->type);
    param = param->next;
  }

  if (metadata->decl->type.tag != VOID_T)
    fprintf(file, "%%%s.%zu = ", fname, ++metadata->uses);
  fprintf(file, "call %s %s(", metadata->ir_type, metadata->ir_name);

  size_t size = vecSize(&args);
  for (size_t i = 0; i < size; i++) {
    const char* res = *vecGetPtr(&args, i);
    Type* tp        = vecGetPtr(&argtp, i);
    fprintf(file, "%s %s", ir_types[tp->tag], res);
    if (i + 1 < size) {
      fputs(", ", file);
    }
  }
  fputs(")\n", file);

  if (result_name && metadata->decl->type.tag != VOID_T) {
    char buf[SIZE_T_MAX_DIGITS + 1];
    snprintf(buf, sizeof(buf) / sizeof(buf[0]), "%ld", metadata->uses);

    size_t len = 1 + strlen(fname) + 1 + strlen(buf) + 1;
    char* name = (char*) smalloc(len * sizeof(char));
    snprintf(name, len, "%%%s.%zu", fname, metadata->uses);

    *result_name = name;
  } else if (result_name) {
    *result_name = NULL;
  }
  return status;
}

static char* sputs(const char* src, char* dst) {
  while (*src) {
    *dst = *src;
    src++;
    dst++;
  }
  return dst;
}

static inline void print_escape(char* dest, const char* str) {
  while (*str) {
    switch (*str) {
      case '\n':
        dest = sputs("\\0A", dest);
        break;
      case '\t':
        dest = sputs("\\09", dest);
        break;
      case '\\':
        dest = sputs("\\\\", dest);
        break;
      case '\"':
        dest = sputs("\\22", dest);
        break;
      default:
        *dest = *str;
        dest++;
        break;
    }
    str++;
  }
  *dest = '\0';
}

static inline int generate_string_literal(FILE* file, ASTNode* node, const char** result_name) {
  assert(node->kind == NK_STRING_LITERAL);

  int status            = 0;
  static size_t counter = 0;
  size_t local_counter  = counter; // kinda unnecessary
  counter++;

  const char* str   = node->data.asStringLiteralData.str;
  unsigned long len = strlen(str) + 1;
  char* estr        = (char*) smalloc(sizeof(char) * (len * 4));
  print_escape(estr, str);
  unsigned long elen = strlen(estr) + 1;

  const char* s = (const char*) smalloc(sizeof(char) * (1 + 3 + 1 + SIZE_T_MAX_DIGITS + 3 + 8 + 2 + SIZE_T_MAX_DIGITS + 3 + 2 + 1 + 1 + 2 + elen + 3 + 1 + 10));
  vecPush(&strings, s);
  sprintf((char*) s, "@str.%zu = constant [%lu x i8] c\"%s\\00\"\n", local_counter, len, estr);
  free((void*) estr);
  fprintf(file, "%%strp.%zu = getelementptr inbounds [%lu x i8], ptr @str.%zu, i32 0, i32 0\n", local_counter, len, local_counter);

  if (result_name) {
    char buf[SIZE_T_MAX_DIGITS + 1];
    snprintf(buf, sizeof(buf) / sizeof(buf[0]), "%zu", local_counter);

    size_t leng = 1 + 4 + 1 + strlen(buf) + 1;
    char* name  = (char*) smalloc(leng * sizeof(char));
    snprintf(name, leng, "%%strp.%zu", local_counter);

    *result_name = name;
  }

  return status;
}

static unsigned char bit(enum TypeKind tk) {
  switch (tk) {
    case NIL_T:
    case NONTYPED_T:
    case ERROR_T:
    case STRING_T:
    case VOID_T:
    case ANYINT_T:
      return 0;
    case INT8_T:
      return 8;
    case INT16_T:
      return 16;
    case INT32_T:
      return 32;
    case INT64_T:
      return 64;
    case BOOL_T:
      return 1;
  }
}

static inline int generate_cast(FILE* file, ASTNode* node, MetaStack* meta, const char** result_name) {
  // well technically, cast is an unary operator, but not today.
  assert(node->kind == NK_CAST);

  int status            = 0;
  static size_t counter = 0;
  size_t local_counter  = counter;
  counter++;

  const char* result = NULL;
  status |= generate_expression(file, node->children, meta, &result);

  Type from = node->children->type;
  Type to   = node->type;

  int b1 = bit(from.tag);
  int b2 = bit(to.tag);

  if (from.tag == to.tag) {
    if (result_name) {
      *result_name = result;
      return status;
    }
  }

  const char* cmd = b1 < b2 ? (from.tag == BOOL_T ? "zext" : "sext") : ("trunc");

  fprintf(file, "%%cast.%zu = %s %s %s to %s\n", local_counter, cmd, ir_types[from.tag], result, ir_types[to.tag]);

  if (result_name) {
    char buf[SIZE_T_MAX_DIGITS + 1];
    snprintf(buf, sizeof(buf) / sizeof(buf[0]), "%zu", local_counter);

    size_t leng = 1 + 4 + 1 + strlen(buf) + 1;
    char* name  = (char*) smalloc(leng * sizeof(char));
    snprintf(name, leng, "%%cast.%zu", local_counter);

    *result_name = name;
  }

  return status;
}

static IdentifierMeta* get_meta(const char* name, MetaStack* meta) {
  size_t size = vecSize(meta);
  for (size_t i = 1; i <= size; i++) {
    MetaTable* current   = vecGetPtr(meta, size - i);
    IdentifierMeta* meta = hashmap_get(current, name);
    if (meta)
      return meta;
  }
  return NULL;
}
