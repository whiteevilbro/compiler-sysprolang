#include "input.h"
#include "lexer.h"
#include "output.h"
#include "parser.h"
#include "sema.h"

#include <bits/getopt_core.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char* argv[]) {
  const char* input_file  = NULL;
  const char* lexer_file  = NULL;
  const char* parser_file = NULL;
  const char* ll_file     = NULL;

  int opt;
  while ((opt = getopt(argc, argv, "l:p:f:i:")) != -1) {
    switch (opt) {
      case 'l':
        lexer_file = optarg;
        break;
      case 'p':
        parser_file = optarg;
        break;
      case 'f':
        input_file = optarg;
        break;
      case 'i':
        ll_file = optarg;
        break;
      default:
usage:
        printf("Usage: splc [-l lexer_outfile] [-p parser_outfile] [-i LLVM_IR_outfile] [-f infile]");
        exit(-1);
    }
  }

  SizeVec newlines = {};

  if (!input_file)
    goto usage;
  const char* buffer = read_file(input_file, &newlines);
  if (!buffer) {
    printf("Couln't read file: %s\n", input_file);
    exit(2);
  }

  int lexer_status, parser_status;
  Lexer lexer;
  init_lexer(&lexer, buffer, NULL, (bool) lexer_file, input_file);

  Parser parser;
  init_parser(&parser, &lexer);

  parser_status = parse(&parser, input_file);
  // Token token;
  // while (get_token(&lexer, &token), token.kind != TK_EOF)
  //   ;
  lexer_status  = lexer.current_status;

  if (lexer_file) {
    output_tokens(lexer_file, lexer.tokens, &newlines);
    if (!parser_file && !ll_file)
      return lexer_status;
  }

  if (parser_file)
    output_ast(parser_file, parser.root, &newlines);

  // int sema_status = 0;
  int sema_status = check(&parser);

  int status = lexer_status || parser_status || sema_status;
  if (status) {
    return status;
  }

  if (ll_file)
    output_ll(ll_file, parser.root);

  return status;
}
