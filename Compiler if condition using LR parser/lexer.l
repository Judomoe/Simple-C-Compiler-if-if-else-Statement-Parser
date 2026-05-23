%{
#include <iostream>
#include <string>
#include "json.hpp"
#include "parser.tab.h" // Ensure this is included

using std::string;
using std::cerr;
using std::endl;

extern bool semanticError;
int line_num = 1;
int column_num = 1;

void update_position() {
    for (int i = 0; yytext[i] != '\0'; i++) {
        if (yytext[i] == '\n') {
            line_num++;
            column_num = 1;
        } else {
            column_num++;
        }
    }
}
%}

%option noyywrap

%%

"int"      { update_position(); return INT; }
"float"    { update_position(); return FLOAT; }
"double"   { update_position(); return DOUBLE; }
"char"     { update_position(); return CHAR; }
"sasa"     { update_position(); return SASA; }   // <<< ADDED SASA TOKEN RULE
"if"       { update_position(); return IF; }
"else"     { update_position(); return ELSE; }
"mazen"    { update_position(); return MAZEN; }

[a-zA-Z_][a-zA-Z0-9_]* { update_position(); yylval.sval = new string(yytext); return ID; }

-?[0-9]+(\.[0-9]*)?([eE][+-]?[0-9]+)?  { update_position(); yylval.sval = new string(yytext); return NUM; }
\'([^\\'\n]|\\[abfnrtv'\\])\'           { update_position(); yylval.sval = new string(yytext); return CHAR_LIT; }
\"([^\\"\n]|\\[abfnrtv"\\])*\"           { update_position(); yylval.sval = new string(yytext); return STR_LIT; }

"+"        { update_position(); return PLUS; }
"-"        { update_position(); return MINUS; }
"*"        { update_position(); return MULT; }
"/"        { update_position(); return DIV; }
"="        { update_position(); return ASSIGN; }
"=="       { update_position(); return EQ; }
"!="       { update_position(); return NE; }
"<"        { update_position(); return LT; }
">"        { update_position(); return GT; }
"<="       { update_position(); return LE; }
">="       { update_position(); return GE; }
"&&"       { update_position(); return AND; }
"||"       { update_position(); return OR; }
"!"        { update_position(); return NOT; }

"("        { update_position(); return LPAREN; }
")"        { update_position(); return RPAREN; }
"{"        { update_position(); return LBRACE; }
"}"        { update_position(); return RBRACE; }
";"        { update_position(); return SEMI; }
","        { update_position(); return COMMA; }

"//".* { update_position(); /* Skip single-line comments */ }
"/*"([^*]|\*+[^*/])*\*+"/" { update_position(); /* Skip multi-line comments */ }

[ \t]+     { update_position(); /* Skip spaces/tabs */ }
\n         { line_num++; column_num = 1; }

.          {
    cerr << "Lexer Error (Line " << line_num << ", Column " << column_num
         << "): Invalid character '" << yytext << "'" << endl;
    semanticError = true;
    update_position();
}

%%

void free_lexer_strings() {
    // Implement cleanup if needed
}