//******************************************************************************
//  @file Little-C.h
//  @author Nicolai Shlapunov
//
//  @details LittleC: compiler of a small subset of C to bytecode and the
//           virtual machine that runs it, header. Named in tribute to Herbert
//           Schildt's Little C. The class uses no dynamic memory: the host
//           gives it a buffer.
//
//  @copyright Copyright (c) 2026, Devtronic & Nicolai Shlapunov
//             All rights reserved.
//
//  @section LICENSE
//
//   SPDX-License-Identifier: BSD-3-Clause
//
//  @section SUPPORT
//
//   Devtronic invests time and resources providing this open source code,
//   please support Devtronic and open-source hardware/software by
//   donations and/or purchasing products from Devtronic.
//
//******************************************************************************

#ifndef Little_C_h
#define Little_C_h

// *****************************************************************************
// ***   Includes   ************************************************************
// *****************************************************************************
#include <stdint.h>
#include <stdarg.h>

// *****************************************************************************
// ***   Defines   *************************************************************
// *****************************************************************************
// Each of them can be defined before this header is included

// Type of bytecode addresses and program text offsets: uint16_t limits the
// program text and the bytecode to 64 KB each, uint32_t to 4 GB
#ifndef LITTLEC_ADDR_TYPE
#define LITTLEC_ADDR_TYPE uint16_t
#endif

// Maximum nesting at compile time: statements, parentheses, calls, prefix
// operators, assignments in assignments. The compiler recurses over it, so it
// limits the native stack: on a Cortex-M4(GCC -Os) up to 184 bytes a level
// plus about 480 bytes, about 4.2 KB for 20.
#ifndef LITTLEC_NEST_DEPTH_MAX
#define LITTLEC_NEST_DEPTH_MAX 20
#endif

// Execution budget of each global initializer(in Compile() and in
// ResetGlobalVariableValue()), in VM instructions. 0 - no limit. Execute() and
// Continue() have slices instead.
#ifndef LITTLEC_EXECUTION_BUDGET
#define LITTLEC_EXECUTION_BUDGET 1000000
#endif

// With a clock, a slice of Execute()/Continue() reads it every this many VM
// instructions
#ifndef LITTLEC_CLOCK_CHECK
#define LITTLEC_CLOCK_CHECK 256
#endif

// Maximum number of characters one output callback call produces
#ifndef LITTLEC_OUTPUT_MAX
#define LITTLEC_OUTPUT_MAX 100
#endif

// *****************************************************************************
// ***   LittleC Class   *******************************************************
// *****************************************************************************
class LittleC
{
  public:
    // Output: printf-style format and arguments for vsnprintf(), false stops
    // the script with "Output aborted"
    typedef bool (*OutputCallback)(void* obj_ptr, const char* fmt, va_list args);

    // Clock for slices of Execute()/Continue(): any tick that counts up and
    // wraps around(milliseconds, timer ticks)
    typedef uint32_t (*ClockFunction)();

    // Types of values: results of functions, types of typed arguments.
    // T_INT and T_FP1...T_FP9 must stay sequential: the fixed-point type with
    // N decimals is T_INT + N.
    enum Type : uint8_t
    {
      T_VOID, // no value
      T_STR,  // string: the value is for GetString()
      T_CHAR, // 8 bit signed
      T_INT,  // 32 bit
      T_FP1,  // fixed-point with 1 decimal
      T_FP2,
      T_FP3,
      T_FP4,
      T_FP5,
      T_FP6,
      T_FP7,
      T_FP8,
      T_FP9   // fixed-point with 9 decimals
    };

    // How a function gets its arguments
    enum ArgsKind : uint8_t
    {
      ARGS_VALUES, // int or char values: args[i]
      ARGS_TYPED,  // any value but void, each with its type: args[2 * i] is
                   // the value, args[2 * i + 1] its type(like print())
      ARGS_STRING  // strings: args[i] is for GetString()
    };

    // Any number of arguments
    static const int ANY_ARGS = -1;

    // Host function: args holds the count arguments, ret receives the result
    // (ignored for T_VOID, cut to 8 bits for T_CHAR). false stops the script
    // with "Function failed".
    typedef bool (*HostFunction)(void* obj_ptr, const int* args, int count, int& ret);

    // Description of a host function: {"name", func} is an int function
    // without arguments
    struct HostFunctionDesc
    {
      const char* name;           // name used by scripts
      HostFunction func;          // the function
      int args = 0;               // number of arguments, ANY_ARGS - any
      uint8_t kind = ARGS_VALUES; // how it gets the arguments
      uint8_t type = T_INT;       // result type: T_VOID, T_CHAR, T_INT or T_FPn
    };

    // *************************************************************************
    // ***   Public: SetOutput   ***********************************************
    // *************************************************************************
    // * Sets the output callback. Without one the output is discarded.
    void SetOutput(OutputCallback clbk, void* obj_ptr);

    // *************************************************************************
    // ***   Public: SetClock   ************************************************
    // *************************************************************************
    // * Sets the clock: slices of Execute()/Continue() are in its ticks.
    // * Without one(nullptr) slices are in VM instructions.
    void SetClock(ClockFunction clk);

    // *************************************************************************
    // ***   Public: SetHostFunctions   ****************************************
    // *************************************************************************
    // * Sets the table of host functions. The table must stay alive. Set it
    // * before CalculateRequiredSize().
    void SetHostFunctions(const HostFunctionDesc* table, int count, void* obj_ptr);

    // *************************************************************************
    // ***   Public: SetPgmBuffer   ********************************************
    // *************************************************************************
    // * Sets the program text: size bytes or up to a null character. The text
    // * must stay unchanged and alive until the next SetPgmBuffer(). Clears
    // * the program and the error.
    void SetPgmBuffer(const char* text, int size);

    // *************************************************************************
    // ***   Public: CalculateRequiredSize   ***********************************
    // *************************************************************************
    // * Checks the syntax and counts the bytes of the buffer for Compile():
    // * globals, tables, bytecode, stack. Compiles the whole program without
    // * writing anything. 0 - error, see GetErrorText().
    int CalculateRequiredSize();

    // *************************************************************************
    // ***   Public: Compile   *************************************************
    // *************************************************************************
    // * Compiles the program into buf(4-byte aligned, at least
    // * CalculateRequiredSize() bytes) and runs the global initializers. Calls
    // * CalculateRequiredSize() itself if the host didn't, so a fixed buffer
    // * works too: "Buffer too small" if it isn't enough. The buffer must stay
    // * alive until the next SetPgmBuffer().
    bool Compile(void* buf, int size);

    // *************************************************************************
    // ***   Public: Execute   *************************************************
    // *************************************************************************
    // * Starts main(). Public globals keep their values between runs, those
    // * below #private are initialized again first. Runs to the
    // * end, or pauses before the next instruction when the slice is used
    // * up: clock ticks with a clock, VM instructions without one, 0 - no
    // * limit. IsRunning() tells a pause from the end, Continue() goes on.
    // * false - error.
    bool Execute(uint32_t slice = 0u);

    // *************************************************************************
    // ***   Public: Continue   ************************************************
    // *************************************************************************
    // * Runs the next slice of a paused run, like Execute(). false - error,
    // * also when nothing is paused. Any other call that runs code, compiles
    // * or sets the program ends a paused run.
    bool Continue(uint32_t slice = 0u);

    // *************************************************************************
    // ***   Public: IsRunning   ***********************************************
    // *************************************************************************
    // * Execute()/Continue() paused in the middle of the run
    inline bool IsRunning() {return running;}

    // *************************************************************************
    // ***   Public: GetGlobalVariablesCnt   ***********************************
    // *************************************************************************
    // * Globals the host sees: those above #private, all without it. The
    // * getters and setters below refuse other indices.
    inline int GetGlobalVariablesCnt() {return compiled ? (int)public_cnt : 0;}

    // *************************************************************************
    // ***   Public: GetGlobalVariableName   ***********************************
    // *************************************************************************
    // * Copies the name, cut to n - 1 characters and null-terminated
    bool GetGlobalVariableName(int idx, char* ptr, int n);

    // *************************************************************************
    // ***   Public: GetGlobalVariableValue   **********************************
    // *************************************************************************
    bool GetGlobalVariableValue(int idx, int& val);

    // *************************************************************************
    // ***   Public: SetGlobalVariableValue   **********************************
    // *************************************************************************
    bool SetGlobalVariableValue(int idx, int val);

    // *************************************************************************
    // ***   Public: ResetGlobalVariableValue   ********************************
    // *************************************************************************
    // * Runs the initializer of the global again
    bool ResetGlobalVariableValue(int idx);

    // *************************************************************************
    // ***   Public: GetGlobalVariableCommentPtr   *****************************
    // *************************************************************************
    // * Pointer to the text after "//" on the line of the global's name,
    // * leading blanks skipped. The comment ends at the end of the line.
    bool GetGlobalVariableCommentPtr(int idx, const char*& ptr);

    // *************************************************************************
    // ***   Public: GetString   ***********************************************
    // *************************************************************************
    // * Text of a string argument of a host function(escapes decoded), cut to
    // * n - 1 characters and null-terminated. Returns the length of the whole
    // * string like snprintf(): n or more means it was cut. -1 - the value
    // * isn't a string or there is no buffer.
    int GetString(int value, char* ptr, int n);

    // *************************************************************************
    // ***   Public: GetErrorText   ********************************************
    // *************************************************************************
    // * Error of the last call, nullptr - no error
    inline const char* GetErrorText() {return error_text;}

    // *************************************************************************
    // ***   Public: GetErrorLine   ********************************************
    // *************************************************************************
    // * Line of the error, from 1
    inline int GetErrorLine() {return error_line;}

    // *************************************************************************
    // ***   Public: GetErrorLinePtr   *****************************************
    // *************************************************************************
    // * Line of the error in the program text after leading blanks, nullptr -
    // * error without position
    inline const char* GetErrorLinePtr() {return error_line_ptr;}

    // *************************************************************************
    // ***   Public: GetErrorLineLen   *****************************************
    // *************************************************************************
    // * Length of the line up to the position of the error
    inline int GetErrorLineLen() {return error_line_len;}

  private:
    // Address type, no address marker
    typedef LITTLEC_ADDR_TYPE Addr;

    // Function table entry
    struct Function
    {
      Addr name;     // offset of the name in the text
      Addr addr;     // bytecode address
      uint8_t type;  // return type
      uint8_t args;  // number of parameters
      uint16_t frame; // frame size in slots
    };

    // Global variable table entry
    struct Global
    {
      Addr name;     // offset of the name in the text
      Addr init;     // bytecode address of the initializer
      uint8_t type;  // type
    };

    // Local variable(compile time only, kept in the stack area)
    struct Local
    {
      Addr name;     // offset of the name in the text
      uint8_t type;  // type
      uint8_t slot;  // slot in the frame
    };

    // Loop or switch being compiled
    struct Breakable;

    // Compiler state
    struct Ctx;

    // Program text and its size
    const char* text = nullptr;
    uint32_t text_size = 0u;

    // Output callback and its object
    OutputCallback output = nullptr;
    void* output_obj = nullptr;

    // Clock for slices
    ClockFunction clock = nullptr;

    // Host functions, their count and object
    const HostFunctionDesc* host = nullptr;
    uint32_t host_cnt = 0u;
    void* host_obj = nullptr;

    // Sizes found by CalculateRequiredSize()
    uint32_t required_size = 0u;
    uint32_t code_size = 0u;
    uint32_t stack_size = 0u;
    uint32_t globals_cnt = 0u;
    uint32_t functions_cnt = 0u;
    // Globals before #private: the only ones the host sees
    uint32_t public_cnt = 0u;

    // Parts of the buffer, set by Compile()
    int* globals = nullptr;
    int* stack = nullptr;
    Function* functions = nullptr;
    Global* globals_tab = nullptr;
    uint8_t* code = nullptr;
    // Compile() was successful
    bool compiled = false;

    // Paused run: next instruction, stack and frame
    bool running = false;
    uint32_t run_pc = 0u;
    int* run_sp = nullptr;
    int* run_fp = nullptr;

    // Error state
    const char* error_text = nullptr;
    int error_line = 0;
    const char* error_line_ptr = nullptr;
    int error_line_len = 0;

    // *************************************************************************
    // ***   Private: Compiler   ***********************************************
    // *************************************************************************
    bool CompilePass(uint8_t pass, uint32_t& locate);
    bool PreScanFunctions(Ctx& c);
    bool TopDeclaration(Ctx& c);
    bool Directive(Ctx& c);
    bool OwnLine(Ctx& c);
    bool GlobalDeclaration(Ctx& c, uint8_t type, uint32_t name);
    bool FunctionDefinition(Ctx& c, uint8_t type, uint32_t name);
    bool Block(Ctx& c);
    bool Statement(Ctx& c);
    bool StatementBody(Ctx& c);
    bool LocalDeclaration(Ctx& c);
    bool IfStatement(Ctx& c);
    bool WhileStatement(Ctx& c);
    bool DoStatement(Ctx& c);
    bool ForStatement(Ctx& c);
    bool SwitchStatement(Ctx& c);
    bool CaseLabel(Ctx& c);
    bool JumpStatement(Ctx& c);
    bool ReturnStatement(Ctx& c);
    bool Expr(Ctx& c, uint8_t min_prec, uint8_t& type);
    bool Conditional(Ctx& c, uint8_t& type);
    bool Unary(Ctx& c, uint8_t min_prec, uint8_t& type);
    bool Primary(Ctx& c, uint8_t min_prec, uint8_t& type);
    bool Variable(Ctx& c, uint32_t name, uint8_t min_prec, uint8_t& type);
    bool Call(Ctx& c, uint32_t name, uint8_t& type);
    bool Arguments(Ctx& c, uint8_t kind, uint32_t& count);
    bool ConstExpr(Ctx& c, uint8_t min_prec, int& value);
    bool FindVariable(Ctx& c, uint32_t name, bool& global, uint8_t& type, uint32_t& index);
    bool Numeric(Ctx& c, uint8_t type);
    bool Expect(Ctx& c, uint8_t tok, const char* error);
    bool Enter(Ctx& c);
    uint32_t Builtin(uint32_t name);

    // *************************************************************************
    // ***   Private: Code generation   ****************************************
    // *************************************************************************
    bool Emit(Ctx& c, uint8_t byte);
    bool EmitOp(Ctx& c, uint8_t op, int effect);
    bool EmitOp(Ctx& c, uint8_t op, int effect, uint8_t operand);
    bool EmitAddr(Ctx& c, uint32_t addr);
    bool EmitJump(Ctx& c, uint8_t op, int effect, uint32_t& chain);
    bool EmitPush(Ctx& c, int value);
    void Patch(Ctx& c, uint32_t chain, uint32_t target);

    // *************************************************************************
    // ***   Private: Tokenizer   **********************************************
    // *************************************************************************
    bool Next(Ctx& c);
    bool Number(Ctx& c);
    bool Literal(Ctx& c, char quote);
    bool Escape(uint32_t& pos, int& value);
    char At(uint32_t pos);
    uint32_t NameLen(uint32_t pos);
    bool NameEq(uint32_t a, uint32_t b);
    bool NameIs(uint32_t a, const char* str);

    // *************************************************************************
    // ***   Private: Virtual machine   ****************************************
    // *************************************************************************
    bool Run(uint32_t pc, int* sp, int* fp, uint32_t slice, uint32_t limit);
    bool Output(const char* fmt, ...)
#if defined(__GNUC__)
      __attribute__((format(printf, 2, 3)))
#endif
      ;
    bool PrintString(uint32_t pos);
    bool PrintFixed(int value, uint32_t decimals);

    // *************************************************************************
    // ***   Private: Errors   *************************************************
    // *************************************************************************
    bool Error(Ctx& c, const char* error);
    void RuntimeError(const char* error, uint32_t pc);
    void SetError(const char* error, uint32_t pos);
    void SetErrorPos(uint32_t pos);
};

#endif
