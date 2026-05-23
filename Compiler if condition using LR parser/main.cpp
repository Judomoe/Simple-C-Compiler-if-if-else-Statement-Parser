#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <optional>
#include <functional>
#include <iomanip>
#include <algorithm>
#include <stdexcept>
#include <variant>

#include "json.hpp"

using json = nlohmann::json;
using namespace std;

// --- External declarations ---
extern FILE *yyin;
extern int yyparse();
// extern int line_num; // For semantic error line reporting (if available globally)

// --- Global variables ---
json parsedAST;
std::map<std::string, std::string> symbolTable;
std::set<std::string> declaredVariables;
bool semanticError = false;

void declareVariable(const std::string& var_name, const std::string& type_val) {
    if (declaredVariables.count(var_name)) {
        cerr << "Semantic Error: Variable '" << var_name << "' already declared." << endl;
        semanticError = true;
    } else {
        declaredVariables.insert(var_name);
        symbolTable[var_name] = type_val;

        // Check if we're declaring an int and initializing with a float literal
        // This only works if the parser has attached an "init" value in the current scope
        // We'll use a temporary global to detect this (assuming one is passed from decl_item)
    }
}


void checkVariableUsed(const std::string& var_name) {
    if (declaredVariables.find(var_name) == declaredVariables.end()) {
        // cerr << "Semantic Error (Line " << line_num << "): Variable '" << var_name << "' used before declaration." << endl;
        cerr << "Semantic Error: Variable '" << var_name << "' used before declaration." << endl;
        semanticError = true;
    }
}

// --- Optimization Configuration ---
struct OptimizationConfig {
    bool enable_folding = false;
    bool enable_propagation = false;
    bool enable_conditional_dce = false;
    bool enable_cse = false;
    bool enable_dce_redundant_assignments = false;
};

// --- Forward declarations for TAC functions ---
optional<double> tryEvaluateExpr(const json& expr_node, const map<string, double>& constants, const OptimizationConfig& config);
string generateExprTacAndGetResult(const json& expr_node, ostream& tacOpt, map<string, double>& active_constants, int& temp_count, const OptimizationConfig& config, map<string, string>& cse_cache);
void generateStatementListTacOpt(const json& statements, ostream& tacOpt, map<string, double>& active_constants, int& temp_count, const OptimizationConfig& config);
void generateStatementTacOpt(const json& node, ostream& tacOpt, map<string, double>& active_constants, int& temp_count, const OptimizationConfig& config);
optional<bool> tryEvaluateCondition(const json& cond_node, const map<string, double>& constants, const OptimizationConfig& config);
json getStatementsFromBranch(const json& branch_node);
void generateStatementListTacUnopt(const json& statements, ostream& tacOut, int& temp_count);
void generateStatementTacUnopt(const json& node, ostream& tacOut, int& temp_count);
string generateExprTacUnoptRecursive(const json& expr_node, ostream& tacOut, int& temp_count);

// --- Expression Evaluation (Optimized Path) ---
optional<double> tryEvaluateExpr(const json& expr_node, const map<string, double>& constants, const OptimizationConfig& config) {
    if (!expr_node.is_object() || !expr_node.contains("type")) return nullopt;
    const string& type = expr_node["type"].get<string>();

    if (type == "Identifier") {
        if (config.enable_propagation && expr_node.contains("value") && expr_node["value"].is_string()) {
            string var_name = expr_node["value"].get<string>();
            auto it = constants.find(var_name);
            if (it != constants.end()) return it->second;
        }
    } else if (type == "Number") {
        if (expr_node.contains("value") && expr_node["value"].is_string()) {
            try {
                return stod(expr_node["value"].get<string>());
            } catch (const std::invalid_argument&) { /* cerr << "Debug (tryEvaluateExpr): Invalid stod: " << expr_node["value"].get<string>() << endl; */ return nullopt; }
              catch (const std::out_of_range&) { /* cerr << "Debug (tryEvaluateExpr): Out of range stod: " << expr_node["value"].get<string>() << endl; */ return nullopt; }
        }
    } else if (type == "BinaryExpr") {
        if (!config.enable_folding) return nullopt;
        if (!expr_node.contains("lhs") || !expr_node.contains("rhs") || !expr_node.contains("op") || !expr_node["op"].is_string()) return nullopt;

        auto lhs_val = tryEvaluateExpr(expr_node["lhs"], constants, config);
        auto rhs_val = tryEvaluateExpr(expr_node["rhs"], constants, config);

        if (!lhs_val || !rhs_val) return nullopt;
        const string& op = expr_node["op"].get<string>();
        if (op == "+") return *lhs_val + *rhs_val;
        if (op == "-") return *lhs_val - *rhs_val;
        if (op == "*") return *lhs_val * *rhs_val;
        if (op == "/" ) {
            if (*rhs_val != 0.0) return *lhs_val / *rhs_val;
            else return nullopt; // Division by zero
        }
    }
    return nullopt;
}

// --- TAC Generation for Expressions (Optimized Path) ---
string generateExprTacAndGetResult(const json& expr_node, ostream& tacOpt, map<string, double>& active_constants, int& temp_count, const OptimizationConfig& config, map<string, string>& cse_cache) {
    optional<double> const_val = tryEvaluateExpr(expr_node, active_constants, config);
    if (const_val.has_value()) {
        return to_string(const_val.value());
    }

    if (expr_node.is_object() && expr_node.count("type")) {
        string type = expr_node["type"].get<string>();
        if (type == "Identifier" && expr_node.count("value") && expr_node["value"].is_string()) {
            return expr_node["value"].get<string>();
        } else if (type == "Number" && expr_node.count("value") && expr_node["value"].is_string()) {
            return expr_node["value"].get<string>();
        } else if (type == "BinaryExpr" && expr_node.count("lhs") && expr_node.count("op") && expr_node["op"].is_string() && expr_node.count("rhs")) {
            string lhs_res = generateExprTacAndGetResult(expr_node["lhs"], tacOpt, active_constants, temp_count, config, cse_cache);
            string rhs_res = generateExprTacAndGetResult(expr_node["rhs"], tacOpt, active_constants, temp_count, config, cse_cache);
            string op_str = expr_node["op"].get<string>();

            if (config.enable_cse) {
                string cse_key = (op_str == "+" || op_str == "*") ? (min(lhs_res, rhs_res) + op_str + max(lhs_res, rhs_res)) : (lhs_res + op_str + rhs_res);
                auto it = cse_cache.find(cse_key);
                if (it != cse_cache.end()) return it->second;
            }

            string temp_var = "t" + to_string(temp_count++);
            tacOpt << temp_var << " = " << lhs_res << " " << op_str << " " << rhs_res << endl;

            if (config.enable_cse) {
                string cse_key = (op_str == "+" || op_str == "*") ? (min(lhs_res, rhs_res) + op_str + max(lhs_res, rhs_res)) : (lhs_res + op_str + rhs_res);
                cse_cache[cse_key] = temp_var;
            }
            return temp_var;
        } else if ((type == "RelationalExpr" || type == "LogicalExpr") && expr_node.count("op") && expr_node["op"].is_string()) {
             string op_str = expr_node["op"].get<string>();
             string temp_var = "t" + to_string(temp_count++);
             if (type == "LogicalExpr" && op_str == "!" && expr_node.count("expr")) {
                string expr_op = generateExprTacAndGetResult(expr_node["expr"], tacOpt, active_constants, temp_count, config, cse_cache);
                tacOpt << temp_var << " = " << op_str << " " << expr_op << endl;
             } else if (expr_node.count("lhs") && expr_node.count("rhs")) {
                string lhs_op = generateExprTacAndGetResult(expr_node["lhs"], tacOpt, active_constants, temp_count, config, cse_cache);
                string rhs_op = generateExprTacAndGetResult(expr_node["rhs"], tacOpt, active_constants, temp_count, config, cse_cache);
                tacOpt << temp_var << " = " << lhs_op << " " << op_str << " " << rhs_op << endl;
             } else {
                tacOpt << "/* ERROR: Malformed Relational/Logical Expr in Opt TAC: " << expr_node.dump(2) << " */" << endl;
             }
             return temp_var;
        }
    }
    tacOpt << "/* ERROR: Unexpected expr structure in generateExprTacAndGetResult: " << expr_node.dump(2) << " */" << endl;
    return "t_err_opt" + to_string(temp_count++);
}

// --- Condition Evaluation (Optimized Path) ---
optional<bool> tryEvaluateCondition(const json& cond_node, const map<string, double>& constants, const OptimizationConfig& config) {
    if (cond_node.is_object() && cond_node.contains("type")) {
        std::string type = cond_node["type"].get<std::string>();
        if (type == "RelationalExpr" && cond_node.contains("lhs") && cond_node.contains("rhs") && cond_node.contains("op") && cond_node["op"].is_string()) {
            OptimizationConfig eval_config = config; eval_config.enable_folding = true;
            optional<double> lhs_val = tryEvaluateExpr(cond_node["lhs"], constants, eval_config);
            optional<double> rhs_val = tryEvaluateExpr(cond_node["rhs"], constants, eval_config);
            string op = cond_node["op"].get<string>();
            if (lhs_val.has_value() && rhs_val.has_value()) {
                if (op == "<") return *lhs_val < *rhs_val; if (op == ">") return *lhs_val > *rhs_val;
                if (op == "<=") return *lhs_val <= *rhs_val; if (op == ">=") return *lhs_val >= *rhs_val;
                if (op == "==") return *lhs_val == *rhs_val; if (op == "!=") return *lhs_val != *rhs_val;
            }
        } else if (type == "LogicalExpr" && cond_node.contains("op") && cond_node["op"].is_string()) {
            std::string op = cond_node["op"].get<std::string>();
            if (op == "!" && cond_node.contains("expr")) {
                optional<bool> expr_eval = tryEvaluateCondition(cond_node["expr"], constants, config);
                if (expr_eval.has_value()) return !(*expr_eval);
            } else if ((op == "&&" || op == "||") && cond_node.contains("lhs") && cond_node.contains("rhs")) {
                optional<bool> lhs_eval = tryEvaluateCondition(cond_node["lhs"], constants, config);
                if (op == "&&") {
                    if (lhs_eval.has_value() && !(*lhs_eval)) return false;
                    optional<bool> rhs_eval = tryEvaluateCondition(cond_node["rhs"], constants, config);
                    if (lhs_eval.has_value() && rhs_eval.has_value()) return (*lhs_eval) && (*rhs_eval);
                    if (lhs_eval.has_value() && *lhs_eval && !rhs_eval.has_value()) return nullopt;
                } else { // OR
                    if (lhs_eval.has_value() && (*lhs_eval)) return true;
                    optional<bool> rhs_eval = tryEvaluateCondition(cond_node["rhs"], constants, config);
                    if (lhs_eval.has_value() && rhs_eval.has_value()) return (*lhs_eval) || (*rhs_eval);
                    if (lhs_eval.has_value() && !*lhs_eval && !rhs_eval.has_value()) return nullopt;
                }
            }
        }
    }
    return nullopt;
}

// --- Helper to get statements from a branch node ---
json getStatementsFromBranch(const json& branch_node) {
    if (branch_node.is_null()) return json::array();
    if (branch_node.is_object() && branch_node.count("type") && branch_node["type"].get<string>() == "Block") {
        return branch_node.value("statements", json::array());
    } else if (branch_node.is_object() && branch_node.count("type")) {
        return json::array({branch_node});
    } else if (branch_node.is_array()){
         return branch_node;
    }
    // cerr << "Warning (getStatementsFromBranch): Unexpected branch node: " << branch_node.dump(2) << endl;
    return json::array();
}

// --- TAC Generation for Statements (Optimized Path) ---
void generateStatementTacOpt(const json& node, ostream& tacOpt, map<string, double>& active_constants, int& temp_count, const OptimizationConfig& config) {
    if (node.is_null() || !node.count("type") || !node["type"].is_string()) {
        tacOpt << "/* Opt TAC: Skipping null/malformed stmt node */" << endl; return;
    }
    string type = node["type"].get<string>();
    map<string, string> cse_cache_stmt;

    if (type == "Assignment") {
        if (!node.count("lhs") || !node["lhs"].is_string() || !node.count("rhs")) {
            tacOpt << "/* Opt TAC: Malformed Assignment: " << node.dump(2) << " */" << endl; return;
        }
        const string lhs_name = node["lhs"].get<string>();
        const auto& rhs_expr_node = node["rhs"];
        optional<double> eval_rhs = tryEvaluateExpr(rhs_expr_node, active_constants, config);

        if (eval_rhs.has_value()) {
            bool skip_assignment = false;
            if (config.enable_dce_redundant_assignments && config.enable_propagation) {
                auto it = active_constants.find(lhs_name);
                if (it != active_constants.end() && it->second == eval_rhs.value()) {
                    skip_assignment = true; // tacOpt << "/* Opt TAC (DCE): Skipped redundant assignment: " << lhs_name << " = " << to_string(eval_rhs.value()) << " */" << endl;
                }
            }
            if (!skip_assignment) {
                 tacOpt << lhs_name << " = " << to_string(eval_rhs.value()) << endl;
                 if (config.enable_propagation) active_constants[lhs_name] = eval_rhs.value();
            }
        } else {
            string rhs_res_op = generateExprTacAndGetResult(rhs_expr_node, tacOpt, active_constants, temp_count, config, cse_cache_stmt);
            if (config.enable_dce_redundant_assignments && lhs_name == rhs_res_op) {
                // tacOpt << "/* Opt TAC (DCE): Skipped redundant assignment: " << lhs_name << " = " << rhs_res_op << " */" << endl;
            } else {
                tacOpt << lhs_name << " = " << rhs_res_op << endl;
            }
            if (config.enable_propagation) active_constants.erase(lhs_name);
        }
    } else if (type == "Declaration") {
        if (node.count("variables") && node["variables"].is_array()) {
            for (const auto& var_item : node["variables"]) {
                if (!var_item.is_object() || !var_item.count("name") || !var_item["name"].is_string()){
                    tacOpt << "/* Opt TAC: Malformed var item in Decl: " << var_item.dump(2) << " */" << endl; continue;
                }
                string var_name = var_item["name"].get<string>();
                if (var_item.count("init") && !var_item["init"].is_null()) {
                    optional<double> init_val = tryEvaluateExpr(var_item["init"], active_constants, config);
                    if (init_val.has_value()) {
                        tacOpt << var_name << " = " << to_string(init_val.value()) << endl;
                        if (config.enable_propagation) active_constants[var_name] = init_val.value();
                    } else {
                        string init_res_op = generateExprTacAndGetResult(var_item["init"], tacOpt, active_constants, temp_count, config, cse_cache_stmt);
                        tacOpt << var_name << " = " << init_res_op << endl;
                        if (config.enable_propagation) active_constants.erase(var_name);
                    }
                } else {
                    if (config.enable_propagation) active_constants.erase(var_name);
                }
            }
        }
    } else if (type == "IfStatement") {
        if (!node.count("condition") || !node.count("then")) {
            tacOpt << "/* Opt TAC: Malformed IfStmt: " << node.dump(2) << " */" << endl; return;
        }
        const auto& cond_node = node["condition"];
        optional<bool> cond_eval = (config.enable_conditional_dce || config.enable_folding) ? tryEvaluateCondition(cond_node, active_constants, config) : nullopt;

        string l_else = "L_else_" + to_string(temp_count);
        string l_endif = "L_endif_" + to_string(temp_count);
        temp_count++;

        map<string, double> then_consts = active_constants;
        map<string, double> else_consts = active_constants;

        if (config.enable_conditional_dce && cond_eval.has_value()) {
            // tacOpt << "/* Opt TAC (Cond_DCE): Condition evaluated to " << (cond_eval.value() ? "true" : "false") << " */" << endl;
            if (cond_eval.value()) {
                if (node.count("then") && !node["then"].is_null()) {
                    generateStatementListTacOpt(getStatementsFromBranch(node["then"]), tacOpt, then_consts, temp_count, config);
                }
                active_constants = then_consts;
            } else {
                if (node.count("else") && !node["else"].is_null()) {
                    generateStatementListTacOpt(getStatementsFromBranch(node["else"]), tacOpt, else_consts, temp_count, config);
                }
                active_constants = else_consts;
            }
        } else {
            map<string, string> cond_cse_cache;
            if (cond_node.count("type") && cond_node["type"] == "RelationalExpr" && cond_node.count("lhs") && cond_node.count("op") && cond_node.count("rhs")) {
                string lhs = generateExprTacAndGetResult(cond_node["lhs"], tacOpt, active_constants, temp_count, config, cond_cse_cache);
                string rhs = generateExprTacAndGetResult(cond_node["rhs"], tacOpt, active_constants, temp_count, config, cond_cse_cache);
                tacOpt << "ifFalse " << lhs << " " << cond_node["op"].get<string>() << " " << rhs << " goto " << l_else << endl;
            } else if (cond_node.count("type") && (cond_node["type"] == "LogicalExpr" || cond_node["type"] == "Identifier" || cond_node["type"] == "Number")) {
                string res = generateExprTacAndGetResult(cond_node, tacOpt, active_constants, temp_count, config, cond_cse_cache);
                tacOpt << "ifFalse " << res << " goto " << l_else << endl;
            } else {
                tacOpt << "/* Opt TAC: Malformed Cond for If: " << cond_node.dump(2) << " */" << endl;
                tacOpt << "goto " << l_else << endl;
            }

            if (node.count("then") && !node["then"].is_null()) {
                generateStatementListTacOpt(getStatementsFromBranch(node["then"]), tacOpt, then_consts, temp_count, config);
            }

            bool else_present = node.count("else") && !node["else"].is_null();
            if (else_present) tacOpt << "goto " << l_endif << endl;
            tacOpt << l_else << ":" << endl;

            if (else_present) {
                generateStatementListTacOpt(getStatementsFromBranch(node["else"]), tacOpt, else_consts, temp_count, config);
            }
            if (else_present) tacOpt << l_endif << ":" << endl;

            if (config.enable_propagation) {
                map<string, double> merged_consts;
                set<string> all_vars;
                for(auto const& [k, v] : active_constants) all_vars.insert(k);
                for(auto const& [k, v] : then_consts) all_vars.insert(k);
                if(else_present) for(auto const& [k, v] : else_consts) all_vars.insert(k);

                for (const string& var : all_vars) {
                    auto it_then = then_consts.find(var);
                    auto it_else_path = else_present ? else_consts.find(var) : active_constants.find(var); // Use pre-if state if no else clause

                    bool then_has = it_then != then_consts.end();
                    bool else_path_has = else_present ? (it_else_path != else_consts.end()) : (it_else_path != active_constants.end());

                    if (then_has && else_path_has && it_then->second == it_else_path->second) {
                        merged_consts[var] = it_then->second;
                    }
                }
                active_constants = merged_consts;
            }
        }
    } else if (type == "Block") {
        if (node.count("statements") && node["statements"].is_array()){
            generateStatementListTacOpt(node["statements"], tacOpt, active_constants, temp_count, config);
        }
    } else {
        tacOpt << "/* Opt TAC: Unknown stmt type: " << type << ". Node: " << node.dump(2) << " */" << endl;
    }
}

void generateStatementListTacOpt(const json& statements, ostream& tacOpt, map<string, double>& active_constants, int& temp_count, const OptimizationConfig& config) {
    if (!statements.is_array()) { tacOpt << "/* Opt TAC: Stmt list not array. */" << endl; return; }
    for (const auto& stmt : statements) {
        generateStatementTacOpt(stmt, tacOpt, active_constants, temp_count, config);
    }
}

// --- Unoptimized TAC Generation ---
string generateExprTacUnoptRecursive(const json& expr_node, ostream& tacOut, int& temp_count) {
    if (expr_node.is_object() && expr_node.count("type")) {
        string type = expr_node["type"].get<string>();
        if ((type == "Identifier" || type == "Number" || type == "CharLiteral" || type == "StringLiteral") && expr_node.count("value") && expr_node["value"].is_string()) {
            return expr_node["value"].get<string>();
        } else if (type == "BinaryExpr" && expr_node.count("lhs") && expr_node.count("op") && expr_node["op"].is_string() && expr_node.count("rhs")) {
            string lhs = generateExprTacUnoptRecursive(expr_node["lhs"], tacOut, temp_count);
            string rhs = generateExprTacUnoptRecursive(expr_node["rhs"], tacOut, temp_count);
            string temp_var = "t" + to_string(temp_count++);
            tacOut << temp_var << " = " << lhs << " " << expr_node["op"].get<string>() << " " << rhs << endl;
            return temp_var;
        } else if ((type == "RelationalExpr" || type == "LogicalExpr") && expr_node.count("op") && expr_node["op"].is_string()) {
             string op = expr_node["op"].get<string>(); string temp = "t" + to_string(temp_count++);
             if (type == "LogicalExpr" && op == "!" && expr_node.count("expr")) {
                tacOut << temp << " = " << op << " " << generateExprTacUnoptRecursive(expr_node["expr"], tacOut, temp_count) << endl;
             } else if (expr_node.count("lhs") && expr_node.count("rhs")) {
                tacOut << temp << " = " << generateExprTacUnoptRecursive(expr_node["lhs"], tacOut, temp_count) << " " << op << " " << generateExprTacUnoptRecursive(expr_node["rhs"], tacOut, temp_count) << endl;
             } else { tacOut << "/* ERROR: Malformed Rel/Log Expr Unopt: " << expr_node.dump(2) << " */" << endl; }
             return temp;
        }
    }
    tacOut << "/* ERROR: Unexpected expr Unopt: " << expr_node.dump(2) << " */" << endl;
    return "t_err_unopt" + to_string(temp_count++);
}

void generateStatementTacUnopt(const json& node, ostream& tacOut, int& temp_count) {
    if (node.is_null() || !node.count("type") || !node["type"].is_string()) {
        tacOut << "/* Unopt TAC: Skip null/malformed stmt */" << endl; return;
    }
    string type = node["type"].get<string>();

    if (type == "Assignment") {
        if (!node.count("lhs") || !node["lhs"].is_string() || !node.count("rhs")) {
            tacOut << "/* Unopt TAC: Malformed Assign: " << node.dump(2) << " */" << endl; return;
        }
        tacOut << node["lhs"].get<string>() << " = " << generateExprTacUnoptRecursive(node["rhs"], tacOut, temp_count) << endl;
    } else if (type == "Declaration") {
        if (node.count("variables") && node["variables"].is_array()) {
            for (const auto& var_item : node["variables"]) {
                if (!var_item.is_object() || !var_item.count("name") || !var_item["name"].is_string()){
                    tacOut << "/* Unopt TAC: Malformed var item Decl: " << var_item.dump(2) << " */" << endl; continue;
                }
                if (var_item.count("init") && !var_item["init"].is_null()) {
                    tacOut << var_item["name"].get<string>() << " = " << generateExprTacUnoptRecursive(var_item["init"], tacOut, temp_count) << endl;
                }
            }
        }
    } else if (type == "IfStatement") {
        if (!node.count("condition") || !node["condition"].is_object() || !node.count("then")) {
            tacOut << "/* Unopt TAC: Malformed IfStmt: " << node.dump(2) << " */" << endl; return;
        }
        string l_else = "L_else_" + to_string(temp_count); string l_endif = "L_endif_" + to_string(temp_count); temp_count++;
        const auto& cond = node["condition"];

        if (cond.count("type") && cond["type"] == "RelationalExpr" && cond.count("lhs") && cond.count("op") && cond.count("rhs")) {
            tacOut << "ifFalse " << generateExprTacUnoptRecursive(cond["lhs"], tacOut, temp_count) << " " << cond["op"].get<string>() << " " << generateExprTacUnoptRecursive(cond["rhs"], tacOut, temp_count) << " goto " << l_else << endl;
        } else if (cond.count("type") && (cond["type"] == "LogicalExpr" || cond["type"] == "Identifier" || cond["type"] == "Number")) {
            tacOut << "ifFalse " << generateExprTacUnoptRecursive(cond, tacOut, temp_count) << " goto " << l_else << endl;
        } else {
            tacOut << "/* Unopt TAC: Malformed Cond for If: " << cond.dump(2) << " */" << endl; tacOut << "goto " << l_else << endl;
        }

        if (node.count("then") && !node["then"].is_null()) {
            generateStatementListTacUnopt(getStatementsFromBranch(node["then"]), tacOut, temp_count);
        }
        bool else_present = node.count("else") && !node["else"].is_null();
        if (else_present) tacOut << "goto " << l_endif << endl;
        tacOut << l_else << ":" << endl;
        if (else_present) {
            generateStatementListTacUnopt(getStatementsFromBranch(node["else"]), tacOut, temp_count);
        }
        if (else_present) tacOut << l_endif << ":" << endl;

    } else if (type == "Block") {
        if (node.count("statements") && node["statements"].is_array()){
            generateStatementListTacUnopt(node["statements"], tacOut, temp_count);
        }
    } else {
        tacOut << "/* Unopt TAC: Unknown stmt type: " << type << ". Node: " << node.dump(2) << " */" << endl;
    }
}

void generateStatementListTacUnopt(const json& statements, ostream& tacOut, int& temp_count) {
    if (!statements.is_array()) { tacOut << "/* Unopt TAC: Stmt list not array. */" << endl; return; }
    for (const auto& stmt : statements) {
        generateStatementTacUnopt(stmt, tacOut, temp_count);
    }
}

// --- AST Manipulation Functions ---
json createNormalAST(const json& full_ast_node) {
    if (full_ast_node.is_array()) {
        json stripped_array = json::array();
        for (const auto& item : full_ast_node) stripped_array.push_back(createNormalAST(item));
        return stripped_array;
    } else if (full_ast_node.is_object()) {
        json stripped_object = full_ast_node;
         if (stripped_object.value("type", "") == "Declaration" && stripped_object.contains("datatype")) {
             stripped_object.erase("datatype");
         }
        for (auto& [key, val_node] : stripped_object.items()) {
            if (val_node.is_object() || val_node.is_array()) {
                 stripped_object[key] = createNormalAST(val_node);
            }
        }
        return stripped_object;
    }
    return full_ast_node;
}

json annotateNodeWithSymbolTable(const json& current_node, const std::map<std::string, std::string>& symTable) {
    if (current_node.is_array()) {
        json annotated_array = json::array();
        for (const auto& item : current_node) annotated_array.push_back(annotateNodeWithSymbolTable(item, symTable));
        return annotated_array;
    } else if (current_node.is_object()) {
        json annotated_object = current_node;
        string node_type = annotated_object.value("type", "");

        if (node_type == "Identifier") {
            string var_name = annotated_object.value("value", "");
            auto it = symTable.find(var_name);
            annotated_object["resolved_type"] = (it != symTable.end()) ? it->second : "ERROR_UNDECLARED_IN_ANNOTATION";
        } else if (node_type == "Declaration") {
            if (annotated_object.contains("variables") && annotated_object["variables"].is_array()) {
                for (json& var_item : annotated_object["variables"]) {
                    string var_name = var_item.value("name", "");
                    auto it = symTable.find(var_name);
                    var_item["resolved_type"] = (it != symTable.end()) ? it->second : "ERROR_NOT_IN_SYMTABLE_AFTER_DECL";
                    if (var_item.contains("init") && !var_item["init"].is_null()) {
                        var_item["init"] = annotateNodeWithSymbolTable(var_item["init"], symTable);
                    }
                }
            }
        } else if (node_type == "Assignment") {
            string lhs_name = annotated_object.value("lhs", "");
            auto it = symTable.find(lhs_name);
            annotated_object["lhs_resolved_type"] = (it != symTable.end()) ? it->second : "ERROR_UNDECLARED_LHS_IN_ANNOTATION";
            if (annotated_object.contains("rhs") && !annotated_object["rhs"].is_null()) {
                 annotated_object["rhs"] = annotateNodeWithSymbolTable(annotated_object["rhs"], symTable);
            }
        }

        for (auto& [key, val_node] : annotated_object.items()) {
            if (key == "type" || key == "value" || key == "op" || key == "name" || key == "resolved_type" || key == "lhs_resolved_type" || key == "datatype") continue;
            if ((node_type == "Declaration" && key == "variables") || (node_type == "Assignment" && key == "rhs")) continue;
            if (val_node.is_object() || val_node.is_array()) {
                 annotated_object[key] = annotateNodeWithSymbolTable(val_node, symTable);
            }
        }
        return annotated_object;
    }
    return current_node;
}

json generate_fully_annotated_ast(const json& raw_parser_ast, const std::map<std::string, std::string>& symTable) {
    return annotateNodeWithSymbolTable(raw_parser_ast, symTable);
}

// --- Main Compiler Function ---
int main() {
    const char* input_filename = "input.txt";
    ifstream infile_check(input_filename);
    if (!infile_check.is_open()) {
        cerr << "Error: " << input_filename << " not found or cannot be opened." << endl; return 1;
    }
    infile_check.close();

    yyin = fopen(input_filename, "r");
    if (!yyin) {
        cerr << "Error opening " << input_filename << " for lexer." << endl; return 1;
    }

    semanticError = false;
    symbolTable.clear();
    declaredVariables.clear();
    parsedAST = json(nullptr);

    cout << "--- Bison Parser Start ---" << endl;
    // extern int yydebug; yydebug = 0; // Set to 1 for Bison debug traces
    int parse_result = yyparse();
    cout << "--- Bison Parser Finished ---" << endl;

    if (yyin != stdin && yyin != NULL) { fclose(yyin); yyin = NULL; }

    if (parse_result != 0 || semanticError) {
        cout << "Compilation failed." << endl;
        if (parse_result != 0) cout << "  Parser error status: " << parse_result << endl;
        if (semanticError) cout << "  Semantic error(s) detected." << endl;
        // if (!parsedAST.is_null()){ cout << "Current AST: " << parsedAST.dump(2) << endl; } // Suppressed as requested
        return 1;
    }
    if (parsedAST.is_null() || !parsedAST.is_array()) {
        cout << "Compilation failed: Invalid AST structure." << endl;
        // if (!parsedAST.is_null()) { cout << "AST Content: " << parsedAST.dump(2) << endl; } // Suppressed
        return 1;
    }

    cout << "Normal AST generated: ast.json" << endl;
    ofstream("ast.json") << setw(4) << createNormalAST(parsedAST) << endl;

    cout << "Fully Annotated AST generated: annotated_ast.json" << endl;
    ofstream("annotated_ast.json") << setw(4) << generate_fully_annotated_ast(parsedAST, symbolTable) << endl;

    cout << "Symbol Table generated: symbol_table.txt" << endl;
    ofstream symOut("symbol_table.txt");
    for (const auto& entry : symbolTable) symOut << entry.first << " : " << entry.second << endl;
    symOut.close();

    map<string, double> activeConsts; int tempCount = 0;
    OptimizationConfig cfg; // Default all false

    cout << "--- TAC Generation (Unoptimized) ---" << endl;
    ofstream("tac_unoptimized.txt") << [&]{ ostringstream oss; generateStatementListTacUnopt(parsedAST, oss, tempCount=0); return oss.str(); }();
    cout << "Unoptimized TAC generated: tac_unoptimized.txt" << endl;

    cfg = {true, false, false, false, false}; // Enable folding
    cout << "--- TAC Generation (Optimized Stage 1: Constant Folding) ---" << endl;
    ofstream("tac_opt_stage1_const_folding.txt") << [&]{ ostringstream oss; generateStatementListTacOpt(parsedAST, oss, activeConsts={}, tempCount=0, cfg); return oss.str(); }();
    cout << "Optimized TAC (Stage 1) generated: tac_opt_stage1_const_folding.txt" << endl;

    cfg = {true, true, false, false, false}; // Enable folding, propagation
    cout << "--- TAC Generation (Optimized Stage 2: Constant Propagation & Folding) ---" << endl;
    ofstream("tac_opt_stage2_const_propagation.txt") << [&]{ ostringstream oss; generateStatementListTacOpt(parsedAST, oss, activeConsts={}, tempCount=0, cfg); return oss.str(); }();
    cout << "Optimized TAC (Stage 2) generated: tac_opt_stage2_const_propagation.txt" << endl;

    cfg = {true, true, false, true, false}; // Enable folding, propagation, CSE
    cout << "--- TAC Generation (Optimized Stage 3: CSE, Propagation & Folding) ---" << endl;
    ofstream("tac_opt_stage3_cse.txt") << [&]{ ostringstream oss; generateStatementListTacOpt(parsedAST, oss, activeConsts={}, tempCount=0, cfg); return oss.str(); }();
    cout << "Optimized TAC (Stage 3) generated: tac_opt_stage3_cse.txt" << endl;

    cfg = {true, true, true, true, false}; // Enable folding, propagation, CSE, Cond_DCE
    cout << "--- TAC Generation (Optimized Stage 4: Conditional DCE, CSE, Propagation & Folding) ---" << endl;
    ofstream("tac_opt_stage4_cond_dce.txt") << [&]{ ostringstream oss; generateStatementListTacOpt(parsedAST, oss, activeConsts={}, tempCount=0, cfg); return oss.str(); }();
    cout << "Optimized TAC (Stage 4) generated: tac_opt_stage4_cond_dce.txt" << endl;

    cfg = {true, true, true, true, true}; // All basic optimizations
    cout << "--- TAC Generation (Optimized Stage 5: Full Basic Optimizations) ---" << endl;
    ofstream("tac_opt_stage5_full_optimizations.txt") << [&]{ ostringstream oss; generateStatementListTacOpt(parsedAST, oss, activeConsts={}, tempCount=0, cfg); return oss.str(); }();
    cout << "Optimized TAC (Stage 5 - Full) generated: tac_opt_stage5_full_optimizations.txt" << endl;

    cout << "Compilation successful." << endl;
    return 0;
}