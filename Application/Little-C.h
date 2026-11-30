//******************************************************************************
//  @file Little-C.h
//  @author Nicolai Shlapunov
//
//  @details Application: Little C interpreter, header
//
//  @section ORIGIN
//
//   Based on the Little C interpreter by Herbert Schildt, published in
//   "Building Your Own C Interpreter", Dr. Dobb's Journal, August 1989, and
//   in his books(Osborne/McGraw-Hill). The original code was published
//   without an open source license, so the parts derived from it are NOT
//   covered by the BSD-3-Clause license of this project.
//
//  @copyright Modifications Copyright (c) 2025, Devtronic & Nicolai Shlapunov
//             All rights reserved.
//
//******************************************************************************

// *****************************************************************************
// ***   A Little C interpreter   **********************************************
// *****************************************************************************

// Include for INT32_MAX
#include <stdint.h>
// Include for va_list
#include <stdarg.h>

// Maximum number of functions
#define NUM_FUNC 100

// Maximum number of variables. Includes global variables variables stack for
// local variables.
#define NUM_VARS 200

// Maximum interpreter nesting depth(nested blocks, function calls and
// parenthesized expressions). Each level of program nesting recurses on the
// stack, so the depth must be limited to prevent stack overflow.
#define NEST_DEPTH_MAX 10

// Count work across loop iterations, not just recursive nesting. Each
// public evaluation gets a fresh budget so a runaway script cannot lock
// the Application task indefinitely.
#define TOKEN_BUDGET 250000

class LittleC
{
  public:

    // Output callback: printf-style format and its arguments, ready to pass to
    // vsnprintf(). Format is never a text from the script: script strings are
    // passed as "%s" arguments. One call produces at most one token(80
    // characters) or one number, so a host that streams output needs a
    // buffer of about 100 bytes. Returns false to stop the execution(output
    // buffer is full, write error, etc.) - it ends with "Output aborted" error.
    typedef bool (*OutputCallback)(void* obj_ptr, const char* fmt, va_list args);

    // *************************************************************************
    // ***   Set buffer with program   *****************************************
    // *************************************************************************
    void SetPgmBuffer(char* p_text, int size);

    // *************************************************************************
    // ***   Public: SetOutput   ***********************************************
    // *************************************************************************
    void SetOutput(OutputCallback clbk, void* obj_ptr) {output_clbk = clbk; output_obj = obj_ptr;}

    // *************************************************************************
    // ***   Public: Prescan   *************************************************
    // *************************************************************************
    bool Prescan();

    // *************************************************************************
    // ***   Public: Execute   *************************************************
    // *************************************************************************
    bool Execute();

    // *************************************************************************
    // ***   Public: GetGlobalVariablesCnt   ***********************************
    // *************************************************************************
    int GetGlobalVariablesCnt() {return gvar_index;}

    // *************************************************************************
    // ***   Public: GetGlobalVariableName   ***********************************
    // *************************************************************************
    bool GetGlobalVariableName(int variable_idx, char* ptr, int n);

    // *************************************************************************
    // ***   Public: GetGlobalVariableValue   **********************************
    // *************************************************************************
    bool GetGlobalVariableValue(int variable_idx, int& val);

    // *************************************************************************
    // ***   Public: SetGlobalVariableValue   **********************************
    // *************************************************************************
    bool SetGlobalVariableValue(int variable_idx, int val);

    // *************************************************************************
    // ***   Public: ResetGlobalVariableValue   ********************************
    // *************************************************************************
    bool ResetGlobalVariableValue(int variable_idx);

    // *************************************************************************
    // ***   Public: GetGlobalVariableCommentPtr   *****************************
    // *************************************************************************
    bool GetGlobalVariableCommentPtr(int variable_idx, const char*& ptr);

    // *************************************************************************
    // ***   Public: GetErrorText   ********************************************
    // *************************************************************************
    // Error of the last Prescan(), Execute() or ResetGlobalVariableValue() call,
    // nullptr if there was no error. These calls and SetPgmBuffer() clear it.
    const char* GetErrorText() {return error_text;}

    // *************************************************************************
    // ***   Public: GetErrorLine   ********************************************
    // *************************************************************************
    // Line of the error, starts from 1
    int GetErrorLine() {return error_line;}

    // *************************************************************************
    // ***   Public: GetErrorLinePtr   *****************************************
    // *************************************************************************
    // Line of the program with the error up to the error position(not
    // null-terminated, see GetErrorLineLen()). nullptr if error has no position
    // in the program.
    const char* GetErrorLinePtr() {return error_line_ptr;}

    // *************************************************************************
    // ***   Public: GetErrorLineLen   *****************************************
    // *************************************************************************
    int GetErrorLineLen() {return error_line_len;}

  private:
    enum tok_types {UNDEFTT, DELIMITER, IDENTIFIER, NUMBER, KEYWORD, TEMP, STRING, BLOCK};

    // Add additional C keyword tokens here
    enum tokens {UNDEFTOK, ARG, VOID, CHAR, INT, IF, ELSE, FOR, DO, WHILE, SWITCH, CASE, DEFAULT, RETURN, CONTINUE, BREAK, END};

    // Add additional double operators here (such as ->)
    enum double_ops {LT = 1, LE, GT, GE, EQ, NE, LS, RS, INC, DEC, ADD, SUB, MUL, DIV, MOD, AND, OR};

    // These are the constants used to call sntx_err() when
    // a syntax error occurs. Add more if you like.
    // NOTE: SYNTAX is a generic error message used when
    // nothing else seems appropriate.
    enum error_msg
    {
      SYNTAX, UNBAL_PARENS, NO_EXP, NOT_VAR, NOT_STRING, PARAM_ERR, SEMI_EXPECTED, UNBAL_BRACES, FUNC_UNDEF, TYPE_EXPECTED,
      NEST_FUNC, RET_NOCALL, PAREN_EXPECTED, WHILE_EXPECTED, QUOTE_EXPECTED, TOO_MANY_LVARS, DIV_BY_ZERO,
      DUP_VAR, DUP_FUNC, TOO_LONG_TOKEN, BRACE_EXPECTED, COLON_EXPECTED, UNDEFINED_TOKEN,
      TOO_MANY_FUNCS, TOO_MANY_GVARS, TOO_DEEP_NESTING, EXECUTION_LIMIT, MAIN_NOT_FOUND, OUTPUT_ABORTED, END_ERR
    };

    const char* prog = nullptr;  // current location in source code
    const char* p_buf = nullptr; // points to start of program buffer
    int p_buf_size = 0;          // size of program buffer, needed to validate calculated indexes

    // Output callback and its object
    OutputCallback output_clbk = nullptr;
    void* output_obj = nullptr;

    // Error: message, line, offending line and its length
    const char* error_text = nullptr;
    int error_line = 0;
    const char* error_line_ptr = nullptr;
    int error_line_len = 0;

    // Token
    char token[80];
    char token_type;
    char tok;
    const char* token_ptr;

    int functos = 0;    // index to top of function call stack
    int func_index = 0; // index into function table
    int gvar_index = 0; // index into global variable table
    int lvartos = 0;    // index into local variable stack
    int nest_depth = 0; // current nesting depth(blocks, calls, parentheses) to guard the native stack
    int tokens_remaining = TOKEN_BUDGET;

    // Data type structure
    struct data_type
    {
      int type;  // type of variable
      int value; // value of variable
    };

    // Function return value
    data_type ret_data = {0};

    // An array of these structures will hold the info
    // associated with global and local variables
    struct var_type
    {
      const char* name; // pointer to variable name in the program, should point to the first character
      data_type data;   // variable type and data
    };
    // Variables stack
    var_type var_stack[NUM_VARS];

    // Functions table structure
    struct func_type
    {
      const char* func_name; // pointer to function name in the program, should point to the first character
      const char* loc;       // location of entry point in file
      int ret_type;          // return type of function
    };
    // Functions table
    func_type func_table[NUM_FUNC];

    // This is the value used to to find start of all local variables pushed in the function
    int call_stack[NUM_FUNC];

    // Keyword lookup table structure
    struct commands
    {
      const char* command;
      char tok;
    };

    // Keyword lookup table
    static const commands table[15];

    // Error messages lookup table
    struct err_msg
    {
      error_msg err;
      const char* msg;
    };

    // Error messages
    static const err_msg errors[30];

#if defined(__GNUC__)
    // GCC and Clang check format string against arguments at compile time
    bool Output(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
#else
    bool Output(const char* fmt, ...);
#endif
    void ClearError() {error_text = nullptr; error_line = 0; error_line_ptr = nullptr; error_line_len = 0;}

    bool interp_block(void);
    int find_func(const char* name);
    bool decl_global(void);
    bool decl_local(void);
    bool call(data_type& data);
    bool get_args(int& count);
    bool get_params(int count);
    bool func_ret(void);
    bool local_push(var_type i);
    bool func_pop(int& param);
    bool func_push(int i);
    int  get_var_index(char* var_name);
    bool find_var_by_index(int var_index, data_type& data);
    bool assign_var_by_index(int var_index, data_type data);
    bool assign_var(char* var_name, data_type data);
    bool find_var(char* s, data_type& data);
    bool is_var(char* s);
    bool exec_if(void);
    bool exec_while(void);
    bool exec_do(void);
    bool exec_for(void);
    bool exec_switch(void);
    bool find_eob(void);
    bool eval_exp(data_type& data, bool evaluate_comma = false);
    bool eval_exp00(data_type& data, bool evaluate_comma = true);
    bool eval_exp0(data_type& data);
    bool eval_exp1(data_type& data);
    bool eval_exp2(data_type& data);
    bool eval_exp3(data_type& data);
    bool eval_exp4(data_type& data);
    bool eval_exp5(data_type& data);
    bool atom(data_type& data);
    bool sntx_err(int error, bool result = true);
    bool get_token(void);
    bool get_string_token(int idx);
    void putback(void);
    int look_up(char* s);
    int internal_func(char* s);
    int isdelim(char c);
    int iswhite(char c);
    bool strcomp(const char* str1, const char* str2);

    // "Standard library" functions are declared here so
    // they can be put into the internal function table that
    // follows.
    bool no_arg_func(); // Helper function to prevent copy-paste for functions without arguments

    bool call_putch(data_type&);
    bool call_puts(data_type&);
    bool call_printfp(data_type&);
    bool call_print(data_type&);
    bool call_println(data_type&);
    bool call_abs(data_type&);
    bool call_sqrt(data_type&);

    // SmartPendant specific functions
    bool call_getaxisposx(data_type&);
    bool call_getaxisposy(data_type&);
    bool call_getaxisposz(data_type&);
    bool call_getmetricaxisposx(data_type&);
    bool call_getmetricaxisposy(data_type&);
    bool call_getmetricaxisposz(data_type&);
    bool call_getimperialaxisposx(data_type&);
    bool call_getimperialaxisposy(data_type&);
    bool call_getimperialaxisposz(data_type&);
    bool call_islathediametermode(data_type&);

    // Internal functions structure definition
    struct intern_func_type
    {
      const char* f_name;  // function name
      bool (LittleC::*p)(data_type&); // pointer to the function
    };

    // Internal functions table
    static const intern_func_type intern_func[];
};
