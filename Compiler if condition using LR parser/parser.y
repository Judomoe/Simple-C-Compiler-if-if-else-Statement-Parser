%{
#include <iostream>
#include <string>
#include <map>
#include <set>
#include "json.hpp"

using std::string;
using std::cerr;
using std::endl;
using json = nlohmann::json;

extern int yylex();
extern void yyerror(const char *s);
extern FILE* yyin;

// Semantic hooks
extern std::map<string, string> symbolTable;
extern std::set<string> declaredVariables;
extern bool semanticError;
extern json parsedAST;

// Function prototypes for semantic actions called from parser
void declareVariable(const string& name, const string& type);
void checkVariableUsed(const string& name);
%}
%debug

%union {
    std::string* sval;
    nlohmann::json* jval; // For rules returning JSON objects/arrays
}

// Keywords
%token <sval> ID NUM CHAR_LIT STR_LIT
%token INT FLOAT DOUBLE CHAR SASA IF ELSE MAZEN // <<< ADDED SASA TOKEN

// Operators
%token PLUS MINUS MULT DIV
%token ASSIGN      /* =  */
%token EQ NE LT GT LE GE AND OR NOT

// Punctuation
%token LPAREN RPAREN LBRACE RBRACE SEMI COMMA

// Precedence
%left OR
%left AND
%right NOT
%left PLUS MINUS
%left MULT DIV
%nonassoc LT GT LE GE
%nonassoc EQ NE
%right ASSIGN

// Dangling-else handling
%nonassoc IFX
%nonassoc ELSE

// Types for non-terminals that will build JSON structures
%type <jval> program stmt_list stmt declaration assignment if_stmt condition expr term factor block
%type <jval> decl_list decl_item // decl_list returns an array of decl_items

%start program

%%

program:
    stmt_list {
        parsedAST = *$1;
        delete $1;
    }
    ;

stmt_list:
    /* empty */ {
        $$ = new json(json::array());
    }
    | stmt_list stmt {
        $$ = $1; // $1 is the json::array*
        if ($2 && !$2->is_null()) {
            (*$$).push_back(*$2); // Add the new statement's json
        }
        delete $2; // Delete the json object of the statement itself
    }
    ;

stmt:
    declaration    { $$ = $1; }
    | assignment   { $$ = $1; }
    | if_stmt      { $$ = $1; }
    | block        { $$ = $1; }
    ;

decl_item:
    ID {
        $$ = new json({{"name", *$1}, {"init", nullptr}});
        delete $1;
    }
    | ID ASSIGN expr {
        if (!$3) {
            yyerror("Invalid expression in declaration initializer");
            $$ = new json({{"name", *$1}, {"init", nullptr}});
            delete $1;
        } else {
            $$ = new json({{"name", *$1}, {"init", *$3}});
            delete $1;
            delete $3;
        }
    }
    ;

decl_list:
    decl_item {
        $$ = new json(json::array());
        (*$$).push_back(*$1);
        delete $1;
    }
    | decl_list COMMA decl_item {
        $$ = $1;
        (*$$).push_back(*$3);
        delete $3;
    }
    ;

declaration:
    INT decl_list SEMI {
        $$ = new json();
        (*$$)["type"] = "Declaration";
        (*$$)["datatype"] = "int";
        json& var_list_json = *$2;
        if (var_list_json.is_array()) {
            for (json& var_node : var_list_json) {
                if (var_node.contains("name") && var_node["name"].is_string()) {
                    declareVariable(var_node["name"].get<string>(), "int");
                }
            }
        }
        (*$$)["variables"] = var_list_json;
        delete $2;
    }
    | FLOAT decl_list SEMI {
        $$ = new json();
        (*$$)["type"] = "Declaration";
        (*$$)["datatype"] = "float";
        json& var_list_json = *$2;
        if (var_list_json.is_array()) {
            for (json& var_node : var_list_json) {
                if (var_node.contains("name") && var_node["name"].is_string()) {
                    declareVariable(var_node["name"].get<string>(), "float");
                }
            }
        }
        (*$$)["variables"] = var_list_json;
        delete $2;
    }
    // ***** START OF SASA DECLARATION RULE *****
    | SASA decl_list SEMI {
        $$ = new json();
        (*$$)["type"] = "Declaration";
        (*$$)["datatype"] = "sasa"; // Set datatype in AST to "sasa"
        json& var_list_json = *$2;  // $2 is the json::array* from decl_list

        if (var_list_json.is_array()) {
            for (json& var_node : var_list_json) { // Iterate through the JSON array of decl_items
                if (var_node.contains("name") && var_node["name"].is_string()) {
                    // Call semantic action to declare variable, type is "sasa"
                    declareVariable(var_node["name"].get<string>(), "sasa");
                }
            }
        }
        (*$$)["variables"] = var_list_json; // Assign the array of variable objects
        delete $2; // Delete the json::array* from decl_list
    }
    // ***** END OF SASA DECLARATION RULE *****
    ;

assignment:
    ID ASSIGN expr SEMI {
        if (!$3) {
            yyerror("Invalid expression in assignment");
            $$ = new json(json::object());
            delete $1;
        } else {
            $$ = new json();
            checkVariableUsed(*$1);
            (*$$)["type"] = "Assignment";
            (*$$)["lhs"] = *$1;
            (*$$)["rhs"] = *$3;
            delete $1;
            delete $3;
        }
    }
    ;

if_stmt:
    IF LPAREN condition RPAREN stmt %prec IFX {
        if (!$3 || !$5) {
            yyerror("Invalid if statement structure");
            $$ = new json(json::object());
            if ($3) delete $3;
            if ($5) delete $5;
        } else {
            $$ = new json();
            (*$$)["type"] = "IfStatement";
            (*$$)["condition"] = *$3;
            (*$$)["then"] = *$5;
            delete $3;
            delete $5;
        }
    }
    | IF LPAREN condition RPAREN stmt ELSE stmt {
        if (!$3 || !$5 || !$7) {
            yyerror("Invalid if-else statement structure");
            $$ = new json(json::object());
            if ($3) delete $3;
            if ($5) delete $5;
            if ($7) delete $7;
        } else {
            $$ = new json();
            (*$$)["type"] = "IfStatement";
            (*$$)["condition"] = *$3;
            (*$$)["then"] = *$5;
            (*$$)["else"] = *$7;
            delete $3;
            delete $5;
            delete $7;
        }
    }
    ;

block:
    LBRACE stmt_list RBRACE {
        if (!$2) {
            yyerror("Invalid block structure");
            $$ = new json(json::object());
        } else {
            $$ = new json();
            (*$$)["type"] = "Block";
            (*$$)["statements"] = *$2;
            delete $2;
        }
    }
    ;

condition:
    expr LT expr  {
        if (!$1 || !$3) { yyerror("Invalid expression in condition"); $$ = new json(json::object()); if($1) delete $1; if($3) delete $3; }
        else { $$ = new json({{"type", "RelationalExpr"},{"lhs", *$1}, {"op", "<"}, {"rhs", *$3}}); delete $1; delete $3; }
    }
    | expr GT expr  {
        if (!$1 || !$3) { yyerror("Invalid expression in condition"); $$ = new json(json::object()); if($1) delete $1; if($3) delete $3; }
        else { $$ = new json({{"type", "RelationalExpr"},{"lhs", *$1}, {"op", ">"}, {"rhs", *$3}}); delete $1; delete $3; }
    }
    | expr LE expr  {
        if (!$1 || !$3) { yyerror("Invalid expression in condition"); $$ = new json(json::object()); if($1) delete $1; if($3) delete $3; }
        else { $$ = new json({{"type", "RelationalExpr"},{"lhs", *$1}, {"op", "<="}, {"rhs", *$3}}); delete $1; delete $3; }
    }
    | expr GE expr  {
        if (!$1 || !$3) { yyerror("Invalid expression in condition"); $$ = new json(json::object()); if($1) delete $1; if($3) delete $3; }
        else { $$ = new json({{"type", "RelationalExpr"},{"lhs", *$1}, {"op", ">="}, {"rhs", *$3}}); delete $1; delete $3; }
    }
    | expr EQ expr  {
        if (!$1 || !$3) { yyerror("Invalid expression in condition"); $$ = new json(json::object()); if($1) delete $1; if($3) delete $3; }
        else { $$ = new json({{"type", "RelationalExpr"},{"lhs", *$1}, {"op", "=="}, {"rhs", *$3}}); delete $1; delete $3; }
    }
    | expr NE expr  {
        if (!$1 || !$3) { yyerror("Invalid expression in condition"); $$ = new json(json::object()); if($1) delete $1; if($3) delete $3; }
        else { $$ = new json({{"type", "RelationalExpr"},{"lhs", *$1}, {"op", "!="}, {"rhs", *$3}}); delete $1; delete $3; }
    }
    | condition AND condition {
        if (!$1 || !$3) { yyerror("Invalid logical expression"); $$ = new json(json::object()); if($1) delete $1; if($3) delete $3; }
        else { $$ = new json({{"type", "LogicalExpr"}, {"lhs", *$1}, {"op", "&&"}, {"rhs", *$3}}); delete $1; delete $3; }
    }
    | condition OR condition {
        if (!$1 || !$3) { yyerror("Invalid logical expression"); $$ = new json(json::object()); if($1) delete $1; if($3) delete $3; }
        else { $$ = new json({{"type", "LogicalExpr"}, {"lhs", *$1}, {"op", "||"}, {"rhs", *$3}}); delete $1; delete $3; }
    }
    | NOT condition {
        if (!$2) { yyerror("Invalid negation expression"); $$ = new json(json::object()); }
        else { $$ = new json({{"type", "LogicalExpr"}, {"op", "!"}, {"expr", *$2}}); delete $2; }
    }
    | LPAREN condition RPAREN {
        $$ = $2;
    }
    ;

expr:
    term {
        $$ = $1;
    }
    | expr PLUS term {
        if (!$1 || !$3) { yyerror("Invalid expression"); $$ = new json(json::object()); if($1) delete $1; if($3) delete $3; }
        else { $$ = new json({{"type", "BinaryExpr"}, {"lhs", *$1}, {"op", "+"}, {"rhs", *$3}}); delete $1; delete $3; }
    }
    | expr MINUS term {
        if (!$1 || !$3) { yyerror("Invalid expression"); $$ = new json(json::object()); if($1) delete $1; if($3) delete $3; }
        else { $$ = new json({{"type", "BinaryExpr"}, {"lhs", *$1}, {"op", "-"}, {"rhs", *$3}}); delete $1; delete $3; }
    }
    ;

term:
    factor { $$ = $1; }
    | term MULT factor {
        if (!$1 || !$3) { yyerror("Invalid term"); $$ = new json(json::object()); if($1) delete $1; if($3) delete $3; }
        else { $$ = new json({{"type", "BinaryExpr"}, {"lhs", *$1}, {"op", "*"}, {"rhs", *$3}}); delete $1; delete $3; }
    }
    | term DIV factor {
        if (!$1 || !$3) { yyerror("Invalid term"); $$ = new json(json::object()); if($1) delete $1; if($3) delete $3; }
        else { $$ = new json({{"type", "BinaryExpr"}, {"lhs", *$1}, {"op", "/"}, {"rhs", *$3}}); delete $1; delete $3; }
    }
    ;

factor:
    ID  {
        $$ = new json({{"type", "Identifier"}, {"value", *$1}});
        checkVariableUsed(*$1);
        delete $1;
    }
    | NUM {
        $$ = new json({{"type", "Number"}, {"value", *$1}});
        delete $1;
    }
    | CHAR_LIT {
        $$ = new json({{"type", "CharLiteral"}, {"value", *$1}});
        delete $1;
    }
    | STR_LIT {
        $$ = new json({{"type", "StringLiteral"}, {"value", *$1}});
        delete $1;
    }
    | LPAREN expr RPAREN {
        $$ = $2;
    }
    | MAZEN factor {
        if (!$2) {
            yyerror("Invalid expression after MAZEN keyword");
            $$ = new json(json::object());
        } else {
            json* two_literal_node = new json({{"type", "Number"}, {"value", "2"}});
            $$ = new json({
                {"type", "BinaryExpr"},
                {"lhs", *two_literal_node},
                {"op", "*"},
                {"rhs", *$2}
            });
            delete two_literal_node;
            delete $2;
        }
    }
    ;

%%

void yyerror(const char* s) {
    std::cerr << "Parse error: " << s << std::endl;
    semanticError = true;
}