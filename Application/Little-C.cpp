//******************************************************************************
//  @file Little-C.cpp
//  @author Nicolai Shlapunov
//
//  @details LittleC: compiler of a small subset of C to bytecode and the
//           virtual machine that runs it, implementation. Named in tribute to
//           Herbert Schildt's Little C.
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

// How it works
// ------------
// CalculateRequiredSize() compiles the program without writing anything: it
// finds syntax errors and counts the bytecode, the globals, the functions and
// the stack. Every instruction has the same size whatever a name turns out to
// be(a local or a global, a user or a host function, int or char), so the
// count doesn't need to know what names mean. Compile() compiles again into the host's
// buffer: it first records every function's signature(so functions can be
// called before their definition), then resolves names and reports the
// errors that need them. The stack area of the buffer holds the table of
// locals while compiling: the stack isn't used until the code runs.
//
// The virtual machine works on 4-byte value slots. A frame is: parameters,
// return address, caller's frame, locals, then expression temporaries. Its
// size is known at compile time and kept in the function table: a call checks
// that the frame fits the stack, nothing inside the frame needs a check. A
// program without recursion can't use more than the sum of all frames, and
// that is its stack. A program that may recurse gets LITTLEC_RECURSION_FRAMES
// frames of its largest function more; deeper recursion is stopped.
//
// A runtime error keeps the address of the failing instruction and compiles
// the program once more without writing anything, until the bytecode position
// reaches that address: the tokenizer is then at the position in the text.

// *****************************************************************************
// ***   Includes   ************************************************************
// *****************************************************************************
#include "Little-C.h"

#include <stdio.h>
#include <string.h>

// *****************************************************************************
// ***   Checks   **************************************************************
// *****************************************************************************
static_assert(sizeof(int) == 4u, "LittleC needs 32 bit int");

// *****************************************************************************
// ***   Constants   ***********************************************************
// *****************************************************************************

// Address that marks "no address": end of a jump chain, no default label
static const uint32_t NO_ADDR = (uint32_t)(LITTLEC_ADDR_TYPE)(~(LITTLEC_ADDR_TYPE)0u);
// Position that marks "no position" for errors
static const uint32_t NO_POS = 0xFFFFFFFFu;
// Instructions of a run without a limit before it checks again
static const uint32_t NO_LIMIT = 0xFFFFFFFFu;
// Slots of the frame header: return address and caller's frame
static const uint32_t FRAME_HEADER = 2u;
// Largest slot or index an 8 bit operand holds
static const uint32_t MAX_INDEX = 255u;
// Largest number of parameters(bit mask of char parameters)
static const uint32_t MAX_PARAMS = 32u;

// Compiler passes
enum Pass : uint8_t
{
  PASS_PRESCAN, // count, write nothing
  PASS_COMPILE, // write into the buffer
  PASS_LOCATE   // write nothing, stop at a bytecode address
};

// Tokens
enum Token : uint8_t
{
  TK_END,
  TK_NUMBER,
  TK_CHARCONST,
  TK_STRING,
  TK_IDENT,
  // Keywords
  TK_VOID,
  TK_CHAR,
  TK_INT,
  TK_IF,
  TK_ELSE,
  TK_FOR,
  TK_DO,
  TK_WHILE,
  TK_SWITCH,
  TK_CASE,
  TK_DEFAULT,
  TK_RETURN,
  TK_CONTINUE,
  TK_BREAK,
  // Binary operators, in the order of the operator table
  TK_COMMA,
  TK_ASSIGN,
  TK_ADD_ASSIGN,
  TK_SUB_ASSIGN,
  TK_MUL_ASSIGN,
  TK_DIV_ASSIGN,
  TK_MOD_ASSIGN,
  TK_QUESTION,
  TK_OR,
  TK_AND,
  TK_EQ,
  TK_NE,
  TK_LT,
  TK_LE,
  TK_GT,
  TK_GE,
  TK_PLUS,
  TK_MINUS,
  TK_STAR,
  TK_SLASH,
  TK_PERCENT,
  // Other operators
  TK_INC,
  TK_DEC,
  TK_NOT,
  TK_COLON,
  TK_LPAREN,
  TK_RPAREN,
  TK_LBRACE,
  TK_RBRACE,
  TK_SEMI,
  TK_HASH
};

// Keywords, in the order of their tokens
static const char* const KEYWORDS[] =
{
  "void", "char", "int", "if", "else", "for", "do", "while", "switch", "case",
  "default", "return", "continue", "break"
};

// Opcodes. An instruction is the opcode byte and its operands, read with
// memcpy(no alignment). Columns: operands | size in bytes | effect.
// A - size of an address, sizeof(LITTLEC_ADDR_TYPE): 2 by default.
// a, b - the two values on top of the stack, b on the very top.
enum Opcode : uint8_t
{
  OP_HALT,    // -               1    end of the run
  OP_PUSH8,   // s8              2    push the constant
  OP_PUSH16,  // s16             3    push the constant
  OP_PUSH32,  // s32             5    push the constant
  OP_PUSHS,   // addr            1+A  push the text offset of a string literal
  OP_POP,     // -               1    drop the top
  OP_LDL,     // u8 slot         2    push a local: fp[slot]
  OP_LDG,     // u8 index        2    push a global
  OP_STL,     // u8 slot         2    store the top into an int local, the top stays
  OP_STLC,    // u8 slot         2    cut the top to char, store it into a char local, the top stays
  OP_STG,     // u8 index        2    store the top into an int global, the top stays
  OP_STGC,    // u8 index        2    cut the top to char, store it into a char global, the top stays
  OP_INC,     // u8 flags, u8    3    ++/-- of a local or global in place(INC_* flags), push its new or old value
  OP_ZL,      // u8 slot         2    zero a local(a declaration without an initializer)
  OP_CHL,     // u8 slot         2    cut a local to char in place(a char parameter)
  OP_CHR,     // -               1    cut the top to char(return from a char function)
  OP_ADD,     // -               1    pop b, a; push a + b(wraps)
  OP_SUB,     // -               1    pop b, a; push a - b(wraps)
  OP_MUL,     // -               1    pop b, a; push a * b(wraps)
  OP_DIV,     // -               1    pop b, a; push a / b; "Division by zero"
  OP_MOD,     // -               1    pop b, a; push a % b; "Division by zero"
  OP_EQ,      // -               1    pop b, a; push a == b(0 or 1)
  OP_NE,      // -               1    pop b, a; push a != b(0 or 1)
  OP_LT,      // -               1    pop b, a; push a < b(0 or 1)
  OP_LE,      // -               1    pop b, a; push a <= b(0 or 1)
  OP_GT,      // -               1    pop b, a; push a > b(0 or 1)
  OP_GE,      // -               1    pop b, a; push a >= b(0 or 1)
  OP_NEG,     // -               1    top = -top(wraps)
  OP_NOT,     // -               1    top = !top(0 or 1)
  OP_BOOL,    // -               1    top = (top != 0)
  OP_JMP,     // addr            1+A  jump
  OP_JZ,      // addr            1+A  pop; jump if it was 0
  OP_JNZ,     // addr            1+A  pop; jump if it wasn't 0
  OP_ANDJ,    // addr            1+A  &&: if the top is 0 jump(it stays), else pop
  OP_ORJ,     // addr            1+A  ||: if the top isn't 0 make it 1 and jump, else pop
  OP_CASENE,  // s32, addr       5+A  jump if the top isn't the value; the top stays(switch)
  OP_ENTER,   // u8 count        2    reserve count slots for the locals of the function
  OP_CALL,    // u8 func, u8 n   3    call a user function, its n arguments are on the stack
  OP_CALLH,   // u8 func, u8 n   3    call a host function: replace its n arguments(2n slots
              //                      if typed) with the result
  OP_RET,     // u8 n            2    return the top, the frame and its n arguments are dropped
  OP_PRINT,   // u8 n            2    pop n value-type pairs, print them, push 0
  OP_PRINTLN, // u8 n            2    pop n value-type pairs, print them and a new line, push 0
  OP_PUTS,    // -               1    print the string on top and a new line, replace it with 0
  OP_PUTCH,   // -               1    print the low 8 bits of the top as a character, the top stays
  OP_ABS,     // -               1    top = |top|(abs(INT_MIN) is INT_MIN)
  OP_SQRT,    // -               1    top = integer square root of top, 0 for top <= 0
  OP_MULDIV,  // -               1    pop 2; top = a * b / top: 64 bit, rounded
  OP_HYPOT,   // -               1    pop; top = square root of a * a + b * b: 64 bit, rounded
  OP_SINR,    // -               1    pop; top = a * sin(b), b in millidegrees, rounded
  OP_COSR,    // -               1    pop; top = a * cos(b), b in millidegrees, rounded
  OP_ATAN2,   // -               1    pop; top = angle of the point(x = b, y = a) in millidegrees, -179999...180000
  OP_MIN,     // -               1    pop; top = the smaller of a and b
  OP_MAX,     // -               1    pop; top = the bigger of a and b
  OP_CLAMP    // -               1    pop 2; top = value limited to lo...hi, lo > hi is an error
};

// Flags of OP_INC
static const uint8_t INC_GLOBAL = 0x01u;
static const uint8_t INC_CHAR   = 0x02u;
static const uint8_t INC_POST   = 0x04u;
static const uint8_t INC_DEC    = 0x08u;

// Precedences: higher binds tighter
static const uint8_t PREC_COMMA  = 1u;
static const uint8_t PREC_ASSIGN = 2u;
static const uint8_t PREC_COND   = 3u;
static const uint8_t PREC_UNARY  = 10u;

// Binary operators: precedence and opcode, indexed by token - TK_COMMA
static const struct
{
  uint8_t prec;
  uint8_t op;
} OPERATORS[] =
{
  {PREC_COMMA,  OP_HALT}, // ,
  {PREC_ASSIGN, OP_HALT}, // =
  {PREC_ASSIGN, OP_ADD},  // +=
  {PREC_ASSIGN, OP_SUB},  // -=
  {PREC_ASSIGN, OP_MUL},  // *=
  {PREC_ASSIGN, OP_DIV},  // /=
  {PREC_ASSIGN, OP_MOD},  // %=
  {PREC_COND,   OP_HALT}, // ?
  {4u,          OP_ORJ},  // ||
  {5u,          OP_ANDJ}, // &&
  {6u,          OP_EQ},   // ==
  {6u,          OP_NE},   // !=
  {7u,          OP_LT},   // <
  {7u,          OP_LE},   // <=
  {7u,          OP_GT},   // >
  {7u,          OP_GE},   // >=
  {8u,          OP_ADD},  // +
  {8u,          OP_SUB},  // -
  {9u,          OP_MUL},  // *
  {9u,          OP_DIV},  // /
  {9u,          OP_MOD}   // %
};

// No instruction: fp1()...fp9() only give their argument a type
static const uint8_t NO_OP = OP_HALT;

// Built-in function: the fields of LittleC::HostFunctionDesc, with an opcode
// instead of a function
struct BuiltinDesc
{
  const char* name; // name used by scripts
  uint8_t op;       // instruction, NO_OP - none
  int args;         // number of arguments, ANY_ARGS - any
  uint8_t kind;     // how it gets the arguments
  uint8_t type;     // result type
};

// Built-in functions. A new one is a row here and, if it has an instruction of
// its own, a case for it in Run(). ARGS_VALUES and ARGS_STRING instructions
// take their args values from the stack and leave the result in their place,
// an ARGS_TYPED one gets the count as an operand and takes count value-type
// pairs.
static const BuiltinDesc BUILTINS[] =
{
  {"print",   OP_PRINT,   LittleC::ANY_ARGS, LittleC::ARGS_TYPED,  LittleC::T_VOID},
  {"println", OP_PRINTLN, LittleC::ANY_ARGS, LittleC::ARGS_TYPED,  LittleC::T_VOID},
  {"puts",    OP_PUTS,    1,                 LittleC::ARGS_STRING, LittleC::T_VOID},
  {"putch",   OP_PUTCH,   1,                 LittleC::ARGS_VALUES, LittleC::T_INT},
  {"abs",     OP_ABS,     1,                 LittleC::ARGS_VALUES, LittleC::T_INT},
  {"sqrt",    OP_SQRT,    1,                 LittleC::ARGS_VALUES, LittleC::T_INT},
  {"muldiv",  OP_MULDIV,  3,                 LittleC::ARGS_VALUES, LittleC::T_INT},
  {"hypot",   OP_HYPOT,   2,                 LittleC::ARGS_VALUES, LittleC::T_INT},
  {"sinr",    OP_SINR,    2,                 LittleC::ARGS_VALUES, LittleC::T_INT},
  {"cosr",    OP_COSR,    2,                 LittleC::ARGS_VALUES, LittleC::T_INT},
  {"atan2",   OP_ATAN2,   2,                 LittleC::ARGS_VALUES, LittleC::T_INT},
  {"min",     OP_MIN,     2,                 LittleC::ARGS_VALUES, LittleC::T_INT},
  {"max",     OP_MAX,     2,                 LittleC::ARGS_VALUES, LittleC::T_INT},
  {"clamp",   OP_CLAMP,   3,                 LittleC::ARGS_VALUES, LittleC::T_INT},
  {"fp1",     NO_OP,      1,                 LittleC::ARGS_VALUES, LittleC::T_FP1},
  {"fp2",     NO_OP,      1,                 LittleC::ARGS_VALUES, LittleC::T_FP2},
  {"fp3",     NO_OP,      1,                 LittleC::ARGS_VALUES, LittleC::T_FP3},
  {"fp4",     NO_OP,      1,                 LittleC::ARGS_VALUES, LittleC::T_FP4},
  {"fp5",     NO_OP,      1,                 LittleC::ARGS_VALUES, LittleC::T_FP5},
  {"fp6",     NO_OP,      1,                 LittleC::ARGS_VALUES, LittleC::T_FP6},
  {"fp7",     NO_OP,      1,                 LittleC::ARGS_VALUES, LittleC::T_FP7},
  {"fp8",     NO_OP,      1,                 LittleC::ARGS_VALUES, LittleC::T_FP8},
  {"fp9",     NO_OP,      1,                 LittleC::ARGS_VALUES, LittleC::T_FP9}
};
// Number of built-in functions, also "not a built-in"
static const uint32_t BUILTINS_CNT = sizeof(BUILTINS) / sizeof(BUILTINS[0]);

// Largest #recursion_depth: the stack still fits an int
static const uint32_t RECURSION_DEPTH_MAX = 1000u;

// CORDIC for sinr(), cosr(), atan2(): 40 steps, angles in millidegrees
// scaled by 2^ANGLE_SHIFT, lengths scaled by 2^LENGTH_SHIFT - both leave room
// in 64 bits for 32 bit inputs and the growth of the vector(1.65 * 1.42)
static const uint32_t CORDIC_STEPS = 40u;
static const uint32_t ANGLE_SHIFT = 32u;
static const uint32_t LENGTH_SHIFT = 28u;
// atan(2^-i) in millidegrees * 2^32
static const int64_t CORDIC_ATAN[CORDIC_STEPS] =
{
  193273528320000, 114096026022116, 60285206653438, 30601712201999,
  15360239180174, 7687607525180, 3844741809596, 1922488225072,
  961258779584, 480631223236, 240315840801, 120157949048,
  60078978105, 30039489500, 15019744806, 7509872410,
  3754936206, 1877468103, 938734052, 469367026,
  234683513, 117341756, 58670878, 29335439,
  14667720, 7333860, 3666930, 1833465,
  916732, 458366, 229183, 114592,
  57296, 28648, 14324, 7162,
  3581, 1790, 895, 448
};
// 1 / gain of the 40 steps(0.60725293500888...) * 2^48, in two parts:
// r * the whole of it doesn't fit 64 bits
static const int64_t CORDIC_KINV_HI = 2608131496; // bits 47...16
static const int64_t CORDIC_KINV_LO = 17246;      // bits 15...0

// Powers of 10 for fixed-point output
static const uint32_t POW10[] = {1u, 10u, 100u, 1000u, 10000u, 100000u, 1000000u, 10000000u, 100000000u, 1000000000u};

// Error messages
static const char* const ERR_SYNTAX       = "Syntax error";
static const char* const ERR_PAREN        = "Parentheses expected";
static const char* const ERR_QUOTE        = "Closing quote expected";
static const char* const ERR_BRACES       = "Unbalanced braces";
static const char* const ERR_DUP_VAR      = "Duplicate variable name";
static const char* const ERR_DUP_FUNC     = "Duplicate function name";
static const char* const ERR_TYPE         = "Type specifier expected";
static const char* const ERR_SEMI         = "Semicolon expected";
static const char* const ERR_PARAM        = "Parameter error";
static const char* const ERR_NOT_VAR      = "Not a variable";
static const char* const ERR_FUNC_UNDEF   = "Function undefined";
static const char* const ERR_RANGE        = "Result out of range";
static const char* const ERR_CLAMP        = "Clamp limits reversed";
static const char* const ERR_DIV_ZERO     = "Division by zero";
static const char* const ERR_NEST         = "Nesting is too deep";
static const char* const ERR_STACK        = "Script stack overflow";
static const char* const ERR_DIRECTIVE    = "Unknown directive";
static const char* const ERR_DIR_LINE     = "Directive not on its own line";
static const char* const ERR_DIR_FUNC     = "Directive inside a function";
static const char* const ERR_DEPTH        = "Bad recursion depth(0...1000)";
static const char* const ERR_LIMIT        = "Script execution limit exceeded";
static const char* const ERR_NO_MAIN      = "main() not found";
static const char* const ERR_OUTPUT       = "Output aborted";
static const char* const ERR_COLON        = "Colon expected";
static const char* const ERR_WHILE        = "While expected";
static const char* const ERR_BIT_OP       = "Bit operators not supported";
static const char* const ERR_ESCAPE       = "Unknown escape";
static const char* const ERR_NUMBER       = "Number too big";
static const char* const ERR_COMMENT      = "Comment not closed";
static const char* const ERR_VOID         = "Void value used";
static const char* const ERR_VOID_RETURN  = "Void function returns value";
static const char* const ERR_MISMATCH     = "Type mismatch";
static const char* const ERR_BREAK        = "Break outside loop";
static const char* const ERR_CONTINUE     = "Continue outside loop";
static const char* const ERR_CASE         = "Case outside switch";
static const char* const ERR_DUP_CASE     = "Duplicate case";
static const char* const ERR_LISTING      = "Program listing too big";
static const char* const ERR_COMPILED     = "Compiled program too big";
static const char* const ERR_GLOBALS      = "Too many globals";
static const char* const ERR_FUNCTIONS    = "Too many functions";
static const char* const ERR_LOCALS       = "Too many locals";
static const char* const ERR_FUNC_BIG     = "Function too big";
static const char* const ERR_HOSTS        = "Too many host functions";
static const char* const ERR_TOO_MANY     = "Too many arguments";
static const char* const ERR_FAILED       = "Function failed";
static const char* const ERR_BUF_SMALL    = "Buffer too small";
static const char* const ERR_BUF_ALIGN    = "Buffer not aligned";
static const char* const ERR_CHANGED      = "Program text changed";
static const char* const ERR_BYTECODE     = "Bad bytecode";
static const char* const ERR_ORDER        = "Program not compiled";
static const char* const ERR_NOT_RUNNING  = "Program not running";

// *****************************************************************************
// ***   Breakable: loop or switch being compiled   ****************************
// *****************************************************************************
struct LittleC::Breakable
{
  // Enclosing loop or switch
  Breakable* prev = nullptr;
  // This is a switch
  bool is_switch = false;
  // Chain of jumps to the end
  uint32_t breaks = NO_ADDR;
  // Chain of forward jumps to the continue target
  uint32_t continues = NO_ADDR;
  // Backward continue target, NO_ADDR - continue jumps forward
  uint32_t loop_start = NO_ADDR;
  // Switch: pending jump to the next case test
  uint32_t tests = NO_ADDR;
  // Switch: address of the first case test
  uint32_t first_case = NO_ADDR;
  // Switch: number of cases
  uint32_t cases = 0u;
  // Switch: address of the default label, NO_ADDR - none
  uint32_t default_addr = NO_ADDR;
};

// *****************************************************************************
// ***   Ctx: compiler state   *************************************************
// *****************************************************************************
struct LittleC::Ctx
{
  // Pass
  uint8_t pass = PASS_PRESCAN;
  // Tokenizer: position after the current token
  uint32_t pos = 0u;
  // Start of the current token
  uint32_t tok_start = 0u;
  // End of the previous token
  uint32_t prev_end = 0u;
  // Current token
  uint8_t tok = TK_END;
  // Value of a number or character constant
  int value = 0;
  // Bytecode position
  uint32_t here = 0u;
  // PASS_LOCATE: address to stop at, found, position in the text
  uint32_t locate = 0u;
  bool located = false;
  uint32_t locate_pos = 0u;
  // Globals and functions so far
  uint32_t globals = 0u;
  uint32_t funcs = 0u;
  // main() found
  bool main_found = false;
  // Inside a function
  bool in_func = false;
  // Return type of the function
  uint8_t func_type = T_VOID;
  // The function is main()
  bool is_main = false;
  // Parameters of the function
  uint32_t params = 0u;
  // Locals alive and the most at once in the function
  uint32_t locals = 0u;
  uint32_t locals_max = 0u;
  // Entries of the table of locals(parameters too), start of the current
  // block in it and the most entries at once in the program
  uint32_t scope = 0u;
  uint32_t block_scope = 0u;
  uint32_t scope_max = 0u;
  // Expression stack depth and the most in the function
  int depth = 0;
  int depth_max = 0;
  // Sum of the frames of all functions and the largest one, in slots
  uint32_t frame_sum = 0u;
  uint32_t frame_max = 0u;
  // #recursion_depth: the largest one
  uint32_t recursion_depth = 0u;
  // Globals before the first #private, all of them at the end of the pass
  // if there is none
  uint32_t public_globals = 0xFFFFFFFFu;
  // Most stack used outside functions
  int top_max = 0;
  // Nesting
  uint32_t nest = 0u;
  // Innermost loop or switch
  Breakable* brk = nullptr;
};

// *****************************************************************************
// ***   Global: ToChar   ******************************************************
// *****************************************************************************
// * Truncation to a signed 8 bit char
static inline int ToChar(int value)
{
  // Low 8 bits
  int result = value & 0xFF;
  // Sign
  if(result >= 128) result -= 256;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Global: IsNumeric   ***************************************************
// *****************************************************************************
// * int or char: not void, a string or fixed-point
static inline bool IsNumeric(uint8_t type)
{
  return (type == LittleC::T_INT) || (type == LittleC::T_CHAR);
}

// *****************************************************************************
// ***   Global: Wrap   ********************************************************
// *****************************************************************************
// * Unsigned result back to int: two's complement on every supported compiler
static inline int Wrap(uint32_t value)
{
  return (int)value;
}

// *****************************************************************************
// ***   Global: Fits   ********************************************************
// *****************************************************************************
// * 64 bit result fits an int
static inline bool Fits(int64_t value)
{
  return (value >= (int64_t)INT32_MIN) && (value <= (int64_t)INT32_MAX);
}

// *****************************************************************************
// ***   Global: RoundShift   **************************************************
// *****************************************************************************
// * value / 2^shift rounded to nearest, halves away from zero
static int64_t RoundShift(int64_t value, uint32_t shift)
{
  int64_t half = (int64_t)1 << (shift - 1u);
  int64_t result = 0;
  if(value >= 0) result = (value + half) >> shift;
  else result = -((half - value) >> shift);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Global: Sqrt64   ******************************************************
// *****************************************************************************
// * Integer square root, bit by bit, rounded down
static uint64_t Sqrt64(uint64_t value)
{
  uint64_t root = 0u;
  uint64_t bit = (uint64_t)1 << 62;
  while(bit > value) bit >>= 2;
  while(bit != 0u)
  {
    if(value >= root + bit)
    {
      value -= root + bit;
      root = (root >> 1) + bit;
    }
    else
    {
      root >>= 1;
    }
    bit >>= 2;
  }
  // Return result
  return root;
}

// *****************************************************************************
// ***   Global: MulDiv   ******************************************************
// *****************************************************************************
// * a * b / c with a 64 bit product, rounded to nearest(halves away from
// * zero). c isn't 0. false - the result doesn't fit an int.
static bool MulDiv(int a, int b, int c, int& value)
{
  int64_t product = (int64_t)a * b;
  int64_t quotient = product / c;
  int64_t rest = product % c;
  // Rest of at least half of the divisor: one more away from zero
  int64_t rest_abs = (rest < 0) ? -rest : rest;
  int64_t c_abs = (c < 0) ? -(int64_t)c : (int64_t)c;
  if(2 * rest_abs >= c_abs) quotient += ((product < 0) != (c < 0)) ? -1 : 1;
  bool result = Fits(quotient);
  if(result) value = (int)quotient;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Global: Hypot   *******************************************************
// *****************************************************************************
// * Square root of a * a + b * b with 64 bits, rounded to nearest. false -
// * the result doesn't fit an int.
static bool Hypot(int a, int b, int& value)
{
  uint64_t sum = (uint64_t)((int64_t)a * a) + (uint64_t)((int64_t)b * b);
  uint64_t root = Sqrt64(sum);
  // (root + 0.5)^2 = root^2 + root + 0.25: below the sum - round up
  if(sum - root * root > root) root++;
  bool result = (root <= (uint64_t)INT32_MAX);
  if(result) value = (int)root;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Global: SinCos   ******************************************************
// *****************************************************************************
// * r * sin(angle) or r * cos(angle), angle in millidegrees, rounded to
// * nearest. CORDIC turns the vector(r, 0) by the angle. false - the result
// * doesn't fit an int(only r = INT_MIN can do that).
static bool SinCos(int r, int angle, bool cosine, int& value)
{
  // Angle to -180...180 degrees, then to -90...90: CORDIC turns at most
  // 99.9 degrees. sin(180 - a) = sin(a), cos(180 - a) = -cos(a).
  int a = angle % 360000;
  if(a > 180000) a -= 360000;
  if(a < -180000) a += 360000;
  bool negate = false;
  if(a > 90000)
  {
    a = 180000 - a;
    negate = true;
  }
  else if(a < -90000)
  {
    a = -180000 - a;
    negate = true;
  }
  else
  {
    ; // Nothing to do - MISRA rule
  }
  // Vector(r, 0) shortened in advance by the gain of the steps
  int64_t x = ((r * CORDIC_KINV_HI) >> (32u - LENGTH_SHIFT)) + ((r * CORDIC_KINV_LO) >> (48u - LENGTH_SHIFT));
  int64_t y = 0;
  int64_t rest = (int64_t)a * ((int64_t)1 << ANGLE_SHIFT);
  for(uint32_t i = 0u; i < CORDIC_STEPS; i++)
  {
    int64_t dx = x >> i;
    int64_t dy = y >> i;
    if(rest >= 0)
    {
      x -= dy;
      y += dx;
      rest -= CORDIC_ATAN[i];
    }
    else
    {
      x += dy;
      y -= dx;
      rest += CORDIC_ATAN[i];
    }
  }
  int64_t result = RoundShift(cosine ? x : y, LENGTH_SHIFT);
  if(cosine && negate) result = -result;
  // Never more than |r|: the last steps may overshoot by a unit
  int64_t r_abs = (r < 0) ? -(int64_t)r : (int64_t)r;
  if(result > r_abs) result = r_abs;
  if(result < -r_abs) result = -r_abs;
  bool fits = Fits(result);
  if(fits) value = (int)result;
  // Return result
  return fits;
}

// *****************************************************************************
// ***   Global: Atan2   *******************************************************
// *****************************************************************************
// * Angle of the point(x, y) in millidegrees, -179999...180000, rounded to
// * nearest; 0 for(0, 0). CORDIC turns the vector to the x axis and adds up
// * the turns.
static int Atan2(int y, int x)
{
  // Multiplied, not shifted: a left shift of a negative value is undefined
  int64_t vx = (int64_t)x * ((int64_t)1 << LENGTH_SHIFT);
  int64_t vy = (int64_t)y * ((int64_t)1 << LENGTH_SHIFT);
  // Left half: turned by 180 degrees first
  int64_t angle = 0;
  if(vx < 0)
  {
    vx = -vx;
    vy = -vy;
    angle = (int64_t)((y < 0) ? -180000 : 180000) * ((int64_t)1 << ANGLE_SHIFT);
  }
  for(uint32_t i = 0u; (i < CORDIC_STEPS) && (vy != 0); i++)
  {
    int64_t dx = vx >> i;
    int64_t dy = vy >> i;
    if(vy > 0)
    {
      vx += dy;
      vy -= dx;
      angle += CORDIC_ATAN[i];
    }
    else
    {
      vx -= dy;
      vy += dx;
      angle -= CORDIC_ATAN[i];
    }
  }
  int result = (int)RoundShift(angle, ANGLE_SHIFT);
  // -180 degrees is 180
  if(result == -180000) result = 180000;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Global: Calc   ********************************************************
// *****************************************************************************
// * Binary operator for constant expressions. False - division by zero.
static bool Calc(uint8_t op, int a, int b, int& value)
{
  bool result = true;
  // Arithmetic is unsigned: overflow wraps instead of being undefined
  switch(op)
  {
    case OP_ADD: value = Wrap((uint32_t)a + (uint32_t)b); break;
    case OP_SUB: value = Wrap((uint32_t)a - (uint32_t)b); break;
    case OP_MUL: value = Wrap((uint32_t)a * (uint32_t)b); break;
    case OP_DIV:
      if(b == 0) result = false;
      else if(b == -1) value = Wrap(0u - (uint32_t)a); // INT_MIN / -1 is INT_MIN
      else value = a / b;
      break;
    case OP_MOD:
      if(b == 0) result = false;
      else if(b == -1) value = 0; // INT_MIN % -1 is 0
      else value = a % b;
      break;
    case OP_EQ: value = (a == b); break;
    case OP_NE: value = (a != b); break;
    case OP_LT: value = (a < b); break;
    case OP_LE: value = (a <= b); break;
    case OP_GT: value = (a > b); break;
    case OP_GE: value = (a >= b); break;
    case OP_ANDJ: value = ((a != 0) && (b != 0)); break;
    case OP_ORJ: value = ((a != 0) || (b != 0)); break;
    default: result = false; break;
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Global: ReadAddr   ****************************************************
// *****************************************************************************
static inline uint32_t ReadAddr(const uint8_t* ptr)
{
  // Bytecode isn't aligned: copy
  LITTLEC_ADDR_TYPE addr;
  memcpy(&addr, ptr, sizeof(addr));
  // Return it
  return addr;
}

// *****************************************************************************
// ***   Global: ReadInt   *****************************************************
// *****************************************************************************
static inline int ReadInt(const uint8_t* ptr)
{
  // Bytecode isn't aligned: copy
  int32_t value;
  memcpy(&value, ptr, sizeof(value));
  // Return it
  return (int)value;
}

// *****************************************************************************
// ***   Global: IsNameChar   **************************************************
// *****************************************************************************
static inline bool IsNameChar(char ch)
{
  return ((ch >= 'a') && (ch <= 'z')) || ((ch >= 'A') && (ch <= 'Z')) || ((ch >= '0') && (ch <= '9')) || (ch == '_');
}

// *****************************************************************************
// ***   Global: IsDigit   *****************************************************
// *****************************************************************************
static inline bool IsDigit(char ch)
{
  return (ch >= '0') && (ch <= '9');
}

// *****************************************************************************
// ***   Global: Align4   ******************************************************
// *****************************************************************************
static inline uint32_t Align4(uint32_t size)
{
  return (size + 3u) & ~3u;
}

// *****************************************************************************
// ***   Public: SetOutput   ***************************************************
// *****************************************************************************
void LittleC::SetOutput(OutputCallback clbk, void* obj_ptr)
{
  // Callback
  output = clbk;
  // Its object
  output_obj = obj_ptr;
}

// *****************************************************************************
// ***   Public: SetClock   ****************************************************
// *****************************************************************************
void LittleC::SetClock(ClockFunction clk)
{
  clock = clk;
}

// *****************************************************************************
// ***   Public: SetHostFunctions   ********************************************
// *****************************************************************************
void LittleC::SetHostFunctions(const HostFunctionDesc* table, int count, void* obj_ptr)
{
  // Table, no table without a pointer
  host = table;
  host_cnt = ((table != nullptr) && (count > 0)) ? (uint32_t)count : 0u;
  // Object for the functions
  host_obj = obj_ptr;
}

// *****************************************************************************
// ***   Public: SetPgmBuffer   ************************************************
// *****************************************************************************
void LittleC::SetPgmBuffer(const char* txt, int size)
{
  // Program text
  text = txt;
  // Its size: up to size or a null character
  text_size = 0u;
  if((txt != nullptr) && (size > 0))
  {
    const char* end = (const char*)memchr(txt, '\0', (size_t)size);
    text_size = (end != nullptr) ? (uint32_t)(end - txt) : (uint32_t)size;
  }
  // No program
  required_size = 0u;
  code_size = 0u;
  stack_size = 0u;
  globals_cnt = 0u;
  functions_cnt = 0u;
  globals = nullptr;
  stack = nullptr;
  functions = nullptr;
  globals_tab = nullptr;
  code = nullptr;
  compiled = false;
  running = false;
  // No error
  error_text = nullptr;
  SetErrorPos(NO_POS);
}

// *****************************************************************************
// ***   Public: CalculateRequiredSize   ***************************************
// *****************************************************************************
int LittleC::CalculateRequiredSize()
{
  // Clear the error
  error_text = nullptr;
  SetErrorPos(NO_POS);
  // Nothing compiled
  required_size = 0u;
  compiled = false;
  running = false;
  // Every text offset must fit an address
  bool result = (text_size < NO_ADDR);
  if(!result) SetError(ERR_LISTING, NO_POS);
  // Count everything
  uint32_t dummy = 0u;
  if(result) result = CompilePass(PASS_PRESCAN, dummy);
  // Return size, 0 - error
  return result ? (int)required_size : 0;
}

// *****************************************************************************
// ***   Public: Compile   *****************************************************
// *****************************************************************************
bool LittleC::Compile(void* buf, int size)
{
  // Clear the error
  error_text = nullptr;
  SetErrorPos(NO_POS);
  compiled = false;
  running = false;
  // Count first unless CalculateRequiredSize() already did: its error, if
  // any, is the error of Compile()
  bool result = (required_size != 0u) || (CalculateRequiredSize() != 0);
  // Buffer: big enough and aligned
  if(result && ((buf == nullptr) || (size < (int)required_size)))
  {
    SetError(ERR_BUF_SMALL, NO_POS);
    result = false;
  }
  if(result && (((uintptr_t)buf & 3u) != 0u))
  {
    SetError(ERR_BUF_ALIGN, NO_POS);
    result = false;
  }
  if(result)
  {
    // Layout: globals, functions, globals table, code, stack. The stack is
    // last: it grows toward the end of the buffer.
    uint8_t* ptr = (uint8_t*)buf;
    globals = (int*)ptr;
    ptr += globals_cnt * sizeof(int);
    functions = (Function*)ptr;
    ptr += Align4(functions_cnt * sizeof(Function));
    globals_tab = (Global*)ptr;
    ptr += Align4(globals_cnt * sizeof(Global));
    code = ptr;
    ptr += Align4(code_size);
    stack = (int*)ptr;
    // Globals start at zero
    memset(globals, 0, globals_cnt * sizeof(int));
    // Compile
    uint32_t dummy = 0u;
    result = CompilePass(PASS_COMPILE, dummy);
  }
  if(result)
  {
    // Run global initializers in declaration order, each with its budget
    for(uint32_t i = 0u; (i < globals_cnt) && result; i++)
    {
      result = Run(globals_tab[i].init, stack, stack, 0u, LITTLEC_EXECUTION_BUDGET);
    }
  }
  // Compiled only if everything was successful
  compiled = result;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Public: Execute   *****************************************************
// *****************************************************************************
bool LittleC::Execute(uint32_t slice)
{
  // Clear the error, end a paused run
  error_text = nullptr;
  SetErrorPos(NO_POS);
  running = false;
  // Compile() must be done
  bool result = compiled;
  if(!result) SetError(ERR_ORDER, NO_POS);
  // Private globals start fresh: their initializers run again, in declaration
  // order, each with its budget
  for(uint32_t i = public_cnt; (i < globals_cnt) && result; i++)
  {
    result = Run(globals_tab[i].init, stack, stack, 0u, LITTLEC_EXECUTION_BUDGET);
  }
  // Run main() through the call at address 0, on an empty stack
  if(result) result = Run(0u, stack, stack, slice, 0u);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Public: Continue   ****************************************************
// *****************************************************************************
bool LittleC::Continue(uint32_t slice)
{
  // Clear the error
  error_text = nullptr;
  SetErrorPos(NO_POS);
  // A run must be paused
  bool result = running;
  if(!result) SetError(ERR_NOT_RUNNING, NO_POS);
  running = false;
  // Go on where it paused
  if(result) result = Run(run_pc, run_sp, run_fp, slice, 0u);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Public: GetGlobalVariableName   ***************************************
// *****************************************************************************
bool LittleC::GetGlobalVariableName(int idx, char* ptr, int n)
{
  // Check index and buffer
  bool result = compiled && (idx >= 0) && (idx < (int)public_cnt) && (ptr != nullptr) && (n > 0);
  if(result)
  {
    // Name position and length
    uint32_t pos = globals_tab[idx].name;
    uint32_t len = NameLen(pos);
    // Cut to the buffer
    if(len > (uint32_t)n - 1u) len = (uint32_t)n - 1u;
    // Copy and terminate
    memcpy(ptr, &text[pos], len);
    ptr[len] = '\0';
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Public: GetGlobalVariableValue   **************************************
// *****************************************************************************
bool LittleC::GetGlobalVariableValue(int idx, int& val)
{
  // Check index
  bool result = compiled && (idx >= 0) && (idx < (int)public_cnt);
  // Value
  if(result) val = globals[idx];
  // Return result
  return result;
}

// *****************************************************************************
// ***   Public: SetGlobalVariableValue   **************************************
// *****************************************************************************
bool LittleC::SetGlobalVariableValue(int idx, int val)
{
  // Check index
  bool result = compiled && (idx >= 0) && (idx < (int)public_cnt);
  // Value, char is truncated
  if(result) globals[idx] = (globals_tab[idx].type == T_CHAR) ? ToChar(val) : val;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Public: ResetGlobalVariableValue   ************************************
// *****************************************************************************
bool LittleC::ResetGlobalVariableValue(int idx)
{
  // Clear the error
  error_text = nullptr;
  SetErrorPos(NO_POS);
  // The initializer runs on the stack: a paused run ends
  running = false;
  // Check index
  bool result = compiled && (idx >= 0) && (idx < (int)public_cnt);
  if(!result) SetError(ERR_ORDER, NO_POS);
  // Run the initializer
  if(result) result = Run(globals_tab[idx].init, stack, stack, 0u, LITTLEC_EXECUTION_BUDGET);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Public: GetGlobalVariableCommentPtr   *********************************
// *****************************************************************************
bool LittleC::GetGlobalVariableCommentPtr(int idx, const char*& ptr)
{
  // Check index
  bool result = compiled && (idx >= 0) && (idx < (int)public_cnt);
  bool found = false;
  if(result)
  {
    // Start after the name
    uint32_t pos = globals_tab[idx].name;
    pos += NameLen(pos);
    // Look for "//" up to the end of the line
    while(!found && (At(pos) != '\0') && (At(pos) != '\n') && (At(pos) != '\r'))
    {
      char ch = At(pos);
      // Skip literals: "//" in them isn't a comment
      if((ch == '"') || (ch == '\''))
      {
        pos++;
        while((At(pos) != ch) && (At(pos) != '\0') && (At(pos) != '\n') && (At(pos) != '\r'))
        {
          // Escaped character
          if(At(pos) == '\\') pos++;
          pos++;
        }
        if(At(pos) == ch) pos++;
      }
      // Skip a /* */ comment
      else if((ch == '/') && (At(pos + 1u) == '*'))
      {
        pos += 2u;
        while((At(pos) != '\0') && !((At(pos) == '*') && (At(pos + 1u) == '/'))) pos++;
        if(At(pos) != '\0') pos += 2u;
      }
      // Comment found
      else if((ch == '/') && (At(pos + 1u) == '/'))
      {
        // Skip "//" and leading blanks
        pos += 2u;
        while((At(pos) == ' ') || (At(pos) == '\t')) pos++;
        // Pointer to the comment
        ptr = &text[pos];
        found = true;
      }
      else
      {
        pos++;
      }
    }
  }
  // Return result
  return found;
}

// *****************************************************************************
// ***   Public: GetString   ***************************************************
// *****************************************************************************
int LittleC::GetString(int value, char* ptr, int n)
{
  int result = -1;
  uint32_t pos = (uint32_t)value;
  // A string value is the text offset of a literal's opening quote
  if((value >= 0) && (pos < text_size) && (text[pos] == '"') && (ptr != nullptr) && (n > 0))
  {
    result = 0;
    pos++;
    while((At(pos) != '"') && (At(pos) != '\0'))
    {
      // Character or escape
      int ch = At(pos);
      if(ch == '\\') Escape(pos, ch);
      else pos++;
      // Copied while it fits, counted to the end
      if(result < n - 1) ptr[result] = (char)ch;
      result++;
    }
    // Terminate what was copied
    ptr[(result < n - 1) ? result : (n - 1)] = '\0';
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: CompilePass   ************************************************
// *****************************************************************************
// * One pass over the program. PASS_LOCATE: locate is the bytecode address on
// * input and the text position on output, the result is true if found.
bool LittleC::CompilePass(uint8_t pass, uint32_t& locate)
{
  // Compiler state
  Ctx c;
  c.pass = pass;
  c.locate = locate;
  // First token
  bool result = Next(c);
  // Signatures of all functions, so they can be called before definition
  if(result && (pass == PASS_COMPILE)) result = PreScanFunctions(c);
  // Index of main() for the entry call
  uint32_t main_idx = 0u;
  if(result && (pass == PASS_COMPILE))
  {
    // Find main()
    while((main_idx < functions_cnt) && !NameIs(functions[main_idx].name, "main")) main_idx++;
    // CalculateRequiredSize() found it, so it is there unless the text changed
    if(main_idx == functions_cnt)
    {
      SetError(ERR_CHANGED, NO_POS);
      result = false;
    }
  }
  // Address 0: call main(), drop the result, stop
  if(result) result = EmitOp(c, OP_CALL, 1, (uint8_t)main_idx);
  if(result) result = Emit(c, 0u);
  if(result) result = EmitOp(c, OP_POP, -1);
  if(result) result = EmitOp(c, OP_HALT, 0);
  // Top level declarations
  while(result && (c.tok != TK_END))
  {
    result = TopDeclaration(c);
  }
  // main() is required
  if(result && !c.main_found)
  {
    SetError(ERR_NO_MAIN, NO_POS);
    result = false;
  }
  // Without #private every global is public
  if(c.globals < c.public_globals) c.public_globals = c.globals;
  // Results of the pass
  if(pass == PASS_PRESCAN)
  {
    if(result)
    {
      // Counts
      code_size = c.here;
      globals_cnt = c.globals;
      functions_cnt = c.funcs;
      // Globals the host sees
      public_cnt = c.public_globals;
      // Stack: outside functions plus every frame once - no call chain without
      // recursion has a function twice. #recursion_depth adds that many frames
      // of the largest function. At least the table of locals the compiler
      // keeps there.
      uint32_t slots = (uint32_t)c.top_max + c.frame_sum + c.recursion_depth * c.frame_max;
      stack_size = slots * sizeof(int);
      if(stack_size < c.scope_max * sizeof(Local)) stack_size = c.scope_max * sizeof(Local);
      stack_size = Align4(stack_size);
      // Whole buffer
      required_size = globals_cnt * sizeof(int) + Align4(functions_cnt * sizeof(Function)) +
                      Align4(globals_cnt * sizeof(Global)) + Align4(code_size) + stack_size;
    }
  }
  else if(pass == PASS_COMPILE)
  {
    // Everything must match the count: the text could have changed
    if(result && ((c.here != code_size) || (c.globals != globals_cnt) || (c.funcs != functions_cnt)))
    {
      SetError(ERR_CHANGED, NO_POS);
      result = false;
    }
  }
  else
  {
    // Position of the instruction
    locate = c.locate_pos;
    result = c.located;
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: PreScanFunctions   *******************************************
// *****************************************************************************
// * Records name, return type and parameter count of every function, then
// * puts the tokenizer back to the start
bool LittleC::PreScanFunctions(Ctx& c)
{
  bool result = true;
  uint32_t count = 0u;
  while(result && (c.tok != TK_END))
  {
    // Directive: '#', its name and its number, checked by the count pass
    if(c.tok == TK_HASH)
    {
      result = Next(c);
      if(result) result = Next(c);
      if(result && (c.tok == TK_NUMBER)) result = Next(c);
    }
    else
    {
      // Type
      uint8_t type = T_VOID;
      if(c.tok == TK_INT) type = T_INT;
      if(c.tok == TK_CHAR) type = T_CHAR;
      if((c.tok == TK_INT) || (c.tok == TK_CHAR) || (c.tok == TK_VOID)) result = Next(c);
      // Name
      uint32_t name = c.tok_start;
      if(result && (c.tok != TK_IDENT)) result = Error(c, ERR_TYPE);
      if(result) result = Next(c);
      // Function
      if(result && (c.tok == TK_LPAREN))
      {
        // Name must be new
        bool dup = (Builtin(name) != BUILTINS_CNT);
        for(uint32_t i = 0u; i < host_cnt; i++) if(NameIs(name, host[i].name)) dup = true;
        for(uint32_t i = 0u; i < count; i++) if(NameEq(name, functions[i].name)) dup = true;
        if(dup) result = Error(c, ERR_DUP_FUNC);
        // Table has room for what CalculateRequiredSize() counted
        if(result && (count >= functions_cnt))
        {
          SetError(ERR_CHANGED, NO_POS);
          result = false;
        }
        // Parameters: one name each
        uint32_t args = 0u;
        if(result) result = Next(c);
        while(result && (c.tok != TK_RPAREN) && (c.tok != TK_END))
        {
          if(c.tok == TK_IDENT) args++;
          result = Next(c);
        }
        if(result) result = Expect(c, TK_RPAREN, ERR_PAREN);
        // Record it
        if(result)
        {
          functions[count].name = (Addr)name;
          functions[count].addr = (Addr)NO_ADDR;
          functions[count].type = type;
          functions[count].args = (uint8_t)args;
          functions[count].frame = 0u;
          count++;
        }
        // Skip the body
        if(result && (c.tok != TK_LBRACE)) result = Error(c, ERR_SYNTAX);
        uint32_t depth = 0u;
        do
        {
          if(c.tok == TK_LBRACE) depth++;
          if(c.tok == TK_RBRACE) depth--;
          if(c.tok == TK_END) result = Error(c, ERR_BRACES);
          if(result) result = Next(c);
        }
        while(result && (depth > 0u));
      }
      else
      {
        // Global declaration: skip to its semicolon
        while(result && (c.tok != TK_SEMI) && (c.tok != TK_END)) result = Next(c);
        if(result) result = Expect(c, TK_SEMI, ERR_SEMI);
      }
    }
  }
  // Back to the start
  if(result)
  {
    c.pos = 0u;
    result = Next(c);
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: TopDeclaration   *********************************************
// *****************************************************************************
bool LittleC::TopDeclaration(Ctx& c)
{
  bool result = true;
  if(c.tok == TK_HASH)
  {
    result = Directive(c);
  }
  else
  {
    // Type, none means void
    uint8_t type = T_VOID;
    bool has_type = false;
    if((c.tok == TK_INT) || (c.tok == TK_CHAR) || (c.tok == TK_VOID))
    {
      if(c.tok == TK_INT) type = T_INT;
      if(c.tok == TK_CHAR) type = T_CHAR;
      has_type = true;
      result = Next(c);
    }
    // Name
    if(result && (c.tok != TK_IDENT)) result = Error(c, has_type ? ERR_SYNTAX : ERR_TYPE);
    uint32_t name = c.tok_start;
    if(result) result = Next(c);
    // Function or global
    if(result)
    {
      if(c.tok == TK_LPAREN) result = FunctionDefinition(c, type, name);
      else if(type == T_VOID) result = Error(c, ERR_TYPE);
      else result = GlobalDeclaration(c, type, name);
    }
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Directive   **************************************************
// *****************************************************************************
// * #recursion_depth N or #private, alone on its line. Repeated: the largest
// * depth and the first #private count.
bool LittleC::Directive(Ctx& c)
{
  // Name after '#'
  bool result = Next(c);
  uint32_t name = c.tok_start;
  if(result && (c.tok != TK_IDENT)) result = Error(c, ERR_DIRECTIVE);
  if(result && NameIs(name, "private"))
  {
    // Globals declared so far are the ones the host sees
    if(c.globals < c.public_globals) c.public_globals = c.globals;
    result = Next(c);
  }
  else if(result && NameIs(name, "recursion_depth"))
  {
    // Frames of the largest function reserved for recursion
    result = Next(c);
    // Reported after the name: what follows may be on the next line
    if(result && ((c.tok != TK_NUMBER) || ((uint32_t)c.value > RECURSION_DEPTH_MAX)))
    {
      if(c.pass != PASS_LOCATE) SetError(ERR_DEPTH, c.prev_end);
      result = false;
    }
    if(result && ((uint32_t)c.value > c.recursion_depth)) c.recursion_depth = (uint32_t)c.value;
    if(result) result = Next(c);
  }
  else if(result)
  {
    result = Error(c, ERR_DIRECTIVE);
  }
  // Nothing else on its line
  if(result) result = OwnLine(c);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: OwnLine   ****************************************************
// *****************************************************************************
// * The current token is on a later line than the previous one, or the end
bool LittleC::OwnLine(Ctx& c)
{
  bool result = (c.tok == TK_END);
  for(uint32_t i = c.prev_end; (i < c.tok_start) && !result; i++)
  {
    if((At(i) == '\n') || (At(i) == '\r')) result = true;
  }
  // Reported at the end of the directive
  if(!result && (c.pass != PASS_LOCATE)) SetError(ERR_DIR_LINE, c.prev_end);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: GlobalDeclaration   ******************************************
// *****************************************************************************
// * Each global gets its initializer: value, store, stop
bool LittleC::GlobalDeclaration(Ctx& c, uint8_t type, uint32_t name)
{
  bool result = true;
  bool more = true;
  while(result && more)
  {
    // Name must be new
    if(c.pass == PASS_COMPILE)
    {
      bool dup = false;
      for(uint32_t i = 0u; i < c.globals; i++) if(NameEq(name, globals_tab[i].name)) dup = true;
      for(uint32_t i = 0u; i < functions_cnt; i++) if(NameEq(name, functions[i].name)) dup = true;
      if(dup) result = Error(c, ERR_DUP_VAR);
      // Table has room for what CalculateRequiredSize() counted
      if(result && (c.globals >= globals_cnt))
      {
        SetError(ERR_CHANGED, NO_POS);
        result = false;
      }
    }
    // Index must fit an operand
    if(result && (c.globals > MAX_INDEX)) result = Error(c, ERR_GLOBALS);
    uint32_t idx = c.globals;
    // Record it: visible from its own initializer on, like in C
    if(result)
    {
      if(c.pass == PASS_COMPILE)
      {
        globals_tab[idx].name = (Addr)name;
        globals_tab[idx].init = (Addr)c.here;
        globals_tab[idx].type = type;
      }
      c.globals++;
    }
    // Initializer or zero
    if(result && (c.tok == TK_ASSIGN))
    {
      uint8_t t = T_VOID;
      result = Next(c);
      if(result) result = Expr(c, PREC_ASSIGN, t);
      if(result) result = Numeric(c, t);
    }
    else if(result)
    {
      result = EmitPush(c, 0);
    }
    // Store and stop
    if(result) result = EmitOp(c, (type == T_CHAR) ? OP_STGC : OP_STG, 0, (uint8_t)idx);
    if(result) result = EmitOp(c, OP_HALT, 0);
    // Each initializer runs on an empty stack
    c.depth = 0;
    // Next one
    if(result && (c.tok == TK_COMMA))
    {
      result = Next(c);
      name = c.tok_start;
      if(result && (c.tok != TK_IDENT)) result = Error(c, ERR_SYNTAX);
      if(result) result = Next(c);
    }
    else
    {
      more = false;
    }
  }
  // Semicolon
  if(result) result = Expect(c, TK_SEMI, ERR_SEMI);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: FunctionDefinition   *****************************************
// *****************************************************************************
bool LittleC::FunctionDefinition(Ctx& c, uint8_t type, uint32_t name)
{
  bool result = true;
  // main()
  bool is_main = NameIs(name, "main");
  if(is_main && c.main_found) result = Error(c, ERR_DUP_FUNC);
  if(is_main) c.main_found = true;
  // Index must fit an operand
  if(result && (c.funcs > MAX_INDEX)) result = Error(c, ERR_FUNCTIONS);
  // Address: same order as PreScanFunctions() found them
  if(result && (c.pass == PASS_COMPILE)) functions[c.funcs].addr = (Addr)c.here;
  c.funcs++;
  // New function
  c.in_func = true;
  c.func_type = type;
  c.is_main = is_main;
  c.params = 0u;
  c.locals = 0u;
  c.locals_max = 0u;
  c.scope = 0u;
  c.block_scope = 0u;
  c.depth = 0;
  c.depth_max = 0;
  // Parameters
  uint32_t char_params = 0u;
  if(result) result = Next(c);
  if(result && (c.tok == TK_VOID))
  {
    // f(void)
    result = Next(c);
  }
  else
  {
    bool more = (c.tok != TK_RPAREN);
    while(result && more)
    {
      // Type
      uint8_t ptype = (c.tok == TK_CHAR) ? T_CHAR : T_INT;
      if((c.tok != TK_INT) && (c.tok != TK_CHAR)) result = Error(c, ERR_TYPE);
      if(result) result = Next(c);
      // Name
      uint32_t pname = c.tok_start;
      if(result && ((c.tok != TK_IDENT) || (c.params >= MAX_PARAMS))) result = Error(c, ERR_PARAM);
      // Record it in the table of locals
      if(result && (c.pass == PASS_COMPILE))
      {
        Local* table = (Local*)stack;
        for(uint32_t i = 0u; i < c.scope; i++) if(NameEq(pname, table[i].name)) result = Error(c, ERR_DUP_VAR);
        if(result && ((c.scope + 1u) * sizeof(Local) > stack_size))
        {
          SetError(ERR_CHANGED, NO_POS);
          result = false;
        }
        if(result)
        {
          table[c.scope].name = (Addr)pname;
          table[c.scope].type = ptype;
          table[c.scope].slot = (uint8_t)c.params;
        }
      }
      if(result)
      {
        if(ptype == T_CHAR) char_params |= (1u << c.params);
        c.params++;
        c.scope++;
        if(c.scope > c.scope_max) c.scope_max = c.scope;
        result = Next(c);
      }
      // Next one
      if(result && (c.tok == TK_COMMA)) result = Next(c);
      else more = false;
    }
  }
  // main() takes no parameters
  if(result && is_main && (c.params != 0u)) result = Error(c, ERR_PARAM);
  if(result) result = Expect(c, TK_RPAREN, ERR_PAREN);
  // Reserve locals: count is known at the end
  uint32_t enter = c.here;
  if(result) result = EmitOp(c, OP_ENTER, 0, 0u);
  // char parameters are truncated by the function
  for(uint32_t i = 0u; result && (i < c.params); i++)
  {
    if((char_params & (1u << i)) != 0u) result = EmitOp(c, OP_CHL, 0, (uint8_t)i);
  }
  // Body
  if(result && (c.tok != TK_LBRACE)) result = Error(c, ERR_SYNTAX);
  if(result) result = Block(c);
  // Falling off the end returns 0
  if(result) result = EmitPush(c, 0);
  if(result) result = EmitOp(c, OP_RET, -1, (uint8_t)c.params);
  // Number of locals
  if(result && (c.pass == PASS_COMPILE)) code[enter + 1u] = (uint8_t)c.locals_max;
  // Frame: parameters, header, locals, temporaries; the call checks it fits
  uint32_t frame = c.params + FRAME_HEADER + c.locals_max + (uint32_t)c.depth_max;
  if(result && (frame > 0xFFFFu)) result = Error(c, ERR_FUNC_BIG);
  if(result && (c.pass == PASS_COMPILE)) functions[c.funcs - 1u].frame = (uint16_t)frame;
  c.frame_sum += frame;
  if(frame > c.frame_max) c.frame_max = frame;
  // Out of the function
  c.in_func = false;
  c.scope = 0u;
  c.depth = 0;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Block   ******************************************************
// *****************************************************************************
bool LittleC::Block(Ctx& c)
{
  // Scope of the block
  uint32_t block_scope = c.block_scope;
  uint32_t scope = c.scope;
  uint32_t locals = c.locals;
  c.block_scope = c.scope;
  // '{'
  bool result = Next(c);
  // Statements up to '}'
  while(result && (c.tok != TK_RBRACE))
  {
    if(c.tok == TK_END) result = Error(c, ERR_BRACES);
    else result = Statement(c);
  }
  // '}'
  if(result) result = Next(c);
  // Locals of the block are gone
  c.block_scope = block_scope;
  c.scope = scope;
  c.locals = locals;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Statement   **************************************************
// *****************************************************************************
bool LittleC::Statement(Ctx& c)
{
  // Nesting
  bool result = Enter(c);
  if(result) result = StatementBody(c);
  c.nest--;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: StatementBody   **********************************************
// *****************************************************************************
bool LittleC::StatementBody(Ctx& c)
{
  bool result = true;
  switch(c.tok)
  {
    case TK_LBRACE:
      result = Block(c);
      break;
    case TK_SEMI:
      result = Next(c);
      break;
    case TK_HASH:
      result = Error(c, ERR_DIR_FUNC);
      break;
    case TK_INT:
    case TK_CHAR:
      result = LocalDeclaration(c);
      break;
    case TK_IF:
      result = IfStatement(c);
      break;
    case TK_WHILE:
      result = WhileStatement(c);
      break;
    case TK_DO:
      result = DoStatement(c);
      break;
    case TK_FOR:
      result = ForStatement(c);
      break;
    case TK_SWITCH:
      result = SwitchStatement(c);
      break;
    case TK_CASE:
    case TK_DEFAULT:
      result = CaseLabel(c);
      break;
    case TK_BREAK:
    case TK_CONTINUE:
      result = JumpStatement(c);
      break;
    case TK_RETURN:
      result = ReturnStatement(c);
      break;
    default:
    {
      // Expression: any value but a string or fixed-point, dropped
      uint8_t type = T_VOID;
      result = Expr(c, PREC_COMMA, type);
      if(result && (type != T_VOID) && !IsNumeric(type)) result = Error(c, ERR_MISMATCH);
      if(result) result = EmitOp(c, OP_POP, -1);
      if(result) result = Expect(c, TK_SEMI, ERR_SEMI);
      break;
    }
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: LocalDeclaration   *******************************************
// *****************************************************************************
bool LittleC::LocalDeclaration(Ctx& c)
{
  // Type
  uint8_t type = (c.tok == TK_CHAR) ? T_CHAR : T_INT;
  bool result = Next(c);
  bool more = true;
  while(result && more)
  {
    // Name
    uint32_t name = c.tok_start;
    if(c.tok != TK_IDENT) result = Error(c, ERR_SYNTAX);
    // Slot must fit an operand
    uint32_t slot = c.params + FRAME_HEADER + c.locals;
    if(result && (slot > MAX_INDEX)) result = Error(c, ERR_LOCALS);
    // Record it in the table of locals: new in its block
    if(result && (c.pass == PASS_COMPILE))
    {
      Local* table = (Local*)stack;
      for(uint32_t i = c.block_scope; i < c.scope; i++) if(NameEq(name, table[i].name)) result = Error(c, ERR_DUP_VAR);
      if(result && ((c.scope + 1u) * sizeof(Local) > stack_size))
      {
        SetError(ERR_CHANGED, NO_POS);
        result = false;
      }
      if(result)
      {
        table[c.scope].name = (Addr)name;
        table[c.scope].type = type;
        table[c.scope].slot = (uint8_t)slot;
      }
    }
    if(result)
    {
      c.scope++;
      if(c.scope > c.scope_max) c.scope_max = c.scope;
      c.locals++;
      if(c.locals > c.locals_max) c.locals_max = c.locals;
      result = Next(c);
    }
    // Initializer or zero
    if(result && (c.tok == TK_ASSIGN))
    {
      uint8_t t = T_VOID;
      result = Next(c);
      if(result) result = Expr(c, PREC_ASSIGN, t);
      if(result) result = Numeric(c, t);
      if(result) result = EmitOp(c, (type == T_CHAR) ? OP_STLC : OP_STL, 0, (uint8_t)slot);
      if(result) result = EmitOp(c, OP_POP, -1);
    }
    else if(result)
    {
      result = EmitOp(c, OP_ZL, 0, (uint8_t)slot);
    }
    // Next one
    if(result && (c.tok == TK_COMMA)) result = Next(c);
    else more = false;
  }
  // Semicolon
  if(result) result = Expect(c, TK_SEMI, ERR_SEMI);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: IfStatement   ************************************************
// *****************************************************************************
bool LittleC::IfStatement(Ctx& c)
{
  uint8_t type = T_VOID;
  uint32_t else_chain = NO_ADDR;
  uint32_t end_chain = NO_ADDR;
  // Condition
  bool result = Next(c);
  if(result) result = Expect(c, TK_LPAREN, ERR_PAREN);
  if(result) result = Expr(c, PREC_COMMA, type);
  if(result) result = Numeric(c, type);
  if(result) result = Expect(c, TK_RPAREN, ERR_PAREN);
  if(result) result = EmitJump(c, OP_JZ, -1, else_chain);
  // Then
  if(result) result = Statement(c);
  // Else
  if(result && (c.tok == TK_ELSE))
  {
    result = EmitJump(c, OP_JMP, 0, end_chain);
    Patch(c, else_chain, c.here);
    if(result) result = Next(c);
    if(result) result = Statement(c);
    Patch(c, end_chain, c.here);
  }
  else
  {
    Patch(c, else_chain, c.here);
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: WhileStatement   *********************************************
// *****************************************************************************
bool LittleC::WhileStatement(Ctx& c)
{
  uint8_t type = T_VOID;
  // Loop: continue goes back to the condition
  Breakable b;
  b.prev = c.brk;
  b.loop_start = c.here;
  // Condition
  bool result = Next(c);
  if(result) result = Expect(c, TK_LPAREN, ERR_PAREN);
  if(result) result = Expr(c, PREC_COMMA, type);
  if(result) result = Numeric(c, type);
  if(result) result = Expect(c, TK_RPAREN, ERR_PAREN);
  if(result) result = EmitJump(c, OP_JZ, -1, b.breaks);
  // Body
  c.brk = &b;
  if(result) result = Statement(c);
  c.brk = b.prev;
  // Back to the condition
  if(result) result = EmitOp(c, OP_JMP, 0);
  if(result) result = EmitAddr(c, b.loop_start);
  // End
  Patch(c, b.breaks, c.here);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: DoStatement   ************************************************
// *****************************************************************************
bool LittleC::DoStatement(Ctx& c)
{
  uint8_t type = T_VOID;
  // Loop: continue goes forward to the condition
  Breakable b;
  b.prev = c.brk;
  uint32_t start = c.here;
  // Body
  bool result = Next(c);
  c.brk = &b;
  if(result) result = Statement(c);
  c.brk = b.prev;
  // Condition
  if(result) result = Expect(c, TK_WHILE, ERR_WHILE);
  Patch(c, b.continues, c.here);
  if(result) result = Expect(c, TK_LPAREN, ERR_PAREN);
  if(result) result = Expr(c, PREC_COMMA, type);
  if(result) result = Numeric(c, type);
  if(result) result = Expect(c, TK_RPAREN, ERR_PAREN);
  // Back to the body while true
  if(result) result = EmitOp(c, OP_JNZ, -1);
  if(result) result = EmitAddr(c, start);
  if(result) result = Expect(c, TK_SEMI, ERR_SEMI);
  // End
  Patch(c, b.breaks, c.here);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: ForStatement   ***********************************************
// *****************************************************************************
// * The increment is skipped and compiled after the body: the tokenizer goes
// * back to it and then returns past the body
bool LittleC::ForStatement(Ctx& c)
{
  uint8_t type = T_VOID;
  // Scope of a declaration in the initialization
  uint32_t block_scope = c.block_scope;
  uint32_t scope = c.scope;
  uint32_t locals = c.locals;
  c.block_scope = c.scope;
  // Loop: continue goes forward to the increment
  Breakable b;
  b.prev = c.brk;
  // Initialization
  bool result = Next(c);
  if(result) result = Expect(c, TK_LPAREN, ERR_PAREN);
  if(result && ((c.tok == TK_INT) || (c.tok == TK_CHAR)))
  {
    // Declaration takes its semicolon
    result = LocalDeclaration(c);
  }
  else if(result)
  {
    if(c.tok != TK_SEMI)
    {
      result = Expr(c, PREC_COMMA, type);
      if(result && (type != T_VOID) && !IsNumeric(type)) result = Error(c, ERR_MISMATCH);
      if(result) result = EmitOp(c, OP_POP, -1);
    }
    if(result) result = Expect(c, TK_SEMI, ERR_SEMI);
  }
  // Condition
  uint32_t start = c.here;
  if(result && (c.tok != TK_SEMI))
  {
    result = Expr(c, PREC_COMMA, type);
    if(result) result = Numeric(c, type);
    if(result) result = EmitJump(c, OP_JZ, -1, b.breaks);
  }
  if(result) result = Expect(c, TK_SEMI, ERR_SEMI);
  // Skip the increment up to its ')'
  uint32_t incr = c.tok_start;
  uint32_t parens = 0u;
  while(result && !((c.tok == TK_RPAREN) && (parens == 0u)))
  {
    if(c.tok == TK_END) result = Error(c, ERR_PAREN);
    if(c.tok == TK_LPAREN) parens++;
    if(c.tok == TK_RPAREN) parens--;
    if(result) result = Next(c);
  }
  if(result) result = Next(c);
  // Body
  c.brk = &b;
  if(result) result = Statement(c);
  c.brk = b.prev;
  // Increment
  Patch(c, b.continues, c.here);
  uint32_t after = c.tok_start;
  uint32_t prev_end = c.prev_end;
  if(result)
  {
    c.pos = incr;
    result = Next(c);
  }
  if(result && (c.tok != TK_RPAREN))
  {
    result = Expr(c, PREC_COMMA, type);
    if(result && (type != T_VOID) && !IsNumeric(type)) result = Error(c, ERR_MISMATCH);
    if(result) result = EmitOp(c, OP_POP, -1);
  }
  if(result && (c.tok != TK_RPAREN)) result = Error(c, ERR_PAREN);
  // Back to the condition
  if(result) result = EmitOp(c, OP_JMP, 0);
  if(result) result = EmitAddr(c, start);
  // Tokenizer back past the body
  if(result)
  {
    c.pos = after;
    result = Next(c);
    c.prev_end = prev_end;
  }
  // End
  Patch(c, b.breaks, c.here);
  // Locals of the loop are gone
  c.block_scope = block_scope;
  c.scope = scope;
  c.locals = locals;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: SwitchStatement   ********************************************
// *****************************************************************************
// * The value stays on the stack during the body. Each case label tests it
// * and jumps to the next test if it doesn't match; code falling into a label
// * jumps over its test.
bool LittleC::SwitchStatement(Ctx& c)
{
  uint8_t type = T_VOID;
  Breakable b;
  b.prev = c.brk;
  b.is_switch = true;
  // Value
  bool result = Next(c);
  if(result) result = Expect(c, TK_LPAREN, ERR_PAREN);
  if(result) result = Expr(c, PREC_COMMA, type);
  if(result) result = Numeric(c, type);
  if(result) result = Expect(c, TK_RPAREN, ERR_PAREN);
  // To the first test
  if(result) result = EmitJump(c, OP_JMP, 0, b.tests);
  // Body
  c.brk = &b;
  if(result) result = Statement(c);
  c.brk = b.prev;
  // End of the body
  if(result) result = EmitJump(c, OP_JMP, 0, b.breaks);
  // No case matched: default or end
  Patch(c, b.tests, c.here);
  if(result && (b.default_addr != NO_ADDR))
  {
    result = EmitOp(c, OP_JMP, 0);
    if(result) result = EmitAddr(c, b.default_addr);
  }
  // End: drop the value
  Patch(c, b.breaks, c.here);
  if(result) result = EmitOp(c, OP_POP, -1);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: CaseLabel   **************************************************
// *****************************************************************************
bool LittleC::CaseLabel(Ctx& c)
{
  bool result = true;
  // Innermost switch
  Breakable* b = c.brk;
  while((b != nullptr) && !b->is_switch) b = b->prev;
  if(b == nullptr) result = Error(c, ERR_CASE);
  // default:
  if(result && (c.tok == TK_DEFAULT))
  {
    result = Next(c);
    if(result && (b->default_addr != NO_ADDR)) result = Error(c, ERR_DUP_CASE);
    if(result) result = Expect(c, TK_COLON, ERR_COLON);
    if(result) b->default_addr = c.here;
  }
  else if(result)
  {
    // Value
    int value = 0;
    result = Next(c);
    if(result) result = ConstExpr(c, PREC_COND, value);
    // Value must be new: walk the tests emitted so far
    if(result && (c.pass == PASS_COMPILE))
    {
      uint32_t addr = b->first_case;
      for(uint32_t i = 0u; result && (i < b->cases); i++)
      {
        if(ReadInt(&code[addr + 1u]) == value) result = Error(c, ERR_DUP_CASE);
        addr = ReadAddr(&code[addr + 5u]);
      }
    }
    if(result) result = Expect(c, TK_COLON, ERR_COLON);
    // Code falling into the label jumps over the test
    uint32_t skip = NO_ADDR;
    if(result) result = EmitJump(c, OP_JMP, 0, skip);
    // Previous test jumps here when it doesn't match
    Patch(c, b->tests, c.here);
    b->tests = NO_ADDR;
    if(b->cases == 0u) b->first_case = c.here;
    // Test
    if(result) result = EmitOp(c, OP_CASENE, 0);
    for(uint32_t i = 0u; result && (i < 4u); i++)
    {
      int32_t v = value;
      uint8_t bytes[4u];
      memcpy(bytes, &v, sizeof(bytes));
      result = Emit(c, bytes[i]);
    }
    if(result)
    {
      b->tests = c.here;
      result = EmitAddr(c, NO_ADDR);
    }
    Patch(c, skip, c.here);
    b->cases++;
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: JumpStatement   **********************************************
// *****************************************************************************
bool LittleC::JumpStatement(Ctx& c)
{
  bool result = true;
  if(c.tok == TK_BREAK)
  {
    // To the end of the innermost loop or switch
    if(c.brk == nullptr) result = Error(c, ERR_BREAK);
    if(result) result = EmitJump(c, OP_JMP, 0, c.brk->breaks);
  }
  else
  {
    // Innermost loop: drop the values of the switches in between
    Breakable* b = c.brk;
    int depth = c.depth;
    while(result && (b != nullptr) && b->is_switch)
    {
      result = EmitOp(c, OP_POP, -1);
      b = b->prev;
    }
    if(result && (b == nullptr)) result = Error(c, ERR_CONTINUE);
    // Back to the condition or forward to the increment
    if(result && (b->loop_start != NO_ADDR))
    {
      result = EmitOp(c, OP_JMP, 0);
      if(result) result = EmitAddr(c, b->loop_start);
    }
    else if(result)
    {
      result = EmitJump(c, OP_JMP, 0, b->continues);
    }
    // Code after it sees the values as before
    c.depth = depth;
  }
  if(result) result = Next(c);
  if(result) result = Expect(c, TK_SEMI, ERR_SEMI);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: ReturnStatement   ********************************************
// *****************************************************************************
bool LittleC::ReturnStatement(Ctx& c)
{
  uint8_t type = T_VOID;
  bool result = Next(c);
  if(result && (c.tok == TK_SEMI))
  {
    // No value: 0
    result = EmitPush(c, 0);
  }
  else if(result)
  {
    // Value: not in a void function, but main() may return one(it is ignored)
    if((c.func_type == T_VOID) && !c.is_main) result = Error(c, ERR_VOID_RETURN);
    if(result) result = Expr(c, PREC_COMMA, type);
    if(result) result = Numeric(c, type);
    if(result && (c.func_type == T_CHAR)) result = EmitOp(c, OP_CHR, 0);
  }
  if(result) result = EmitOp(c, OP_RET, -1, (uint8_t)c.params);
  if(result) result = Expect(c, TK_SEMI, ERR_SEMI);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Expr   *******************************************************
// *****************************************************************************
// * Precedence climbing: an operand, then binary operators binding at least
// * as tight as min_prec
bool LittleC::Expr(Ctx& c, uint8_t min_prec, uint8_t& type)
{
  // Nesting
  bool result = Enter(c);
  // Left operand
  if(result) result = Unary(c, min_prec, type);
  // Operators
  while(result && (c.tok >= TK_COMMA) && (c.tok <= TK_PERCENT) && (OPERATORS[c.tok - TK_COMMA].prec >= min_prec))
  {
    uint8_t tok = c.tok;
    uint8_t prec = OPERATORS[tok - TK_COMMA].prec;
    uint8_t op = OPERATORS[tok - TK_COMMA].op;
    if(prec == PREC_ASSIGN)
    {
      // A variable takes its assignment itself: here the left isn't one
      result = Error(c, ERR_NOT_VAR);
    }
    else if(tok == TK_COMMA)
    {
      // Left value is dropped
      if((type != T_VOID) && !IsNumeric(type)) result = Error(c, ERR_MISMATCH);
      if(result) result = EmitOp(c, OP_POP, -1);
      if(result) result = Next(c);
      if(result) result = Expr(c, prec + 1u, type);
    }
    else if(tok == TK_QUESTION)
    {
      result = Conditional(c, type);
    }
    else if((tok == TK_AND) || (tok == TK_OR))
    {
      // Short circuit: left decides alone if it is 0 for && or not 0 for ||
      uint8_t rtype = T_VOID;
      uint32_t chain = NO_ADDR;
      result = Numeric(c, type);
      if(result) result = EmitJump(c, op, -1, chain);
      if(result) result = Next(c);
      if(result) result = Expr(c, prec + 1u, rtype);
      if(result) result = Numeric(c, rtype);
      if(result) result = EmitOp(c, OP_BOOL, 0);
      Patch(c, chain, c.here);
      type = T_INT;
    }
    else
    {
      // Arithmetic and comparison: left associative
      uint8_t rtype = T_VOID;
      result = Numeric(c, type);
      if(result) result = Next(c);
      if(result) result = Expr(c, prec + 1u, rtype);
      if(result) result = Numeric(c, rtype);
      if(result) result = EmitOp(c, op, -1);
      type = T_INT;
    }
  }
  c.nest--;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Conditional   ************************************************
// *****************************************************************************
// * cond ? a : b, the condition is compiled already
bool LittleC::Conditional(Ctx& c, uint8_t& type)
{
  uint8_t t1 = T_VOID;
  uint8_t t2 = T_VOID;
  uint32_t else_chain = NO_ADDR;
  uint32_t end_chain = NO_ADDR;
  // Condition
  bool result = Numeric(c, type);
  if(result) result = EmitJump(c, OP_JZ, -1, else_chain);
  // First branch: any expression
  if(result) result = Next(c);
  if(result) result = Expr(c, PREC_COMMA, t1);
  if(result) result = Expect(c, TK_COLON, ERR_COLON);
  if(result) result = EmitJump(c, OP_JMP, 0, end_chain);
  // Second branch: right associative, its value replaces the first one's
  Patch(c, else_chain, c.here);
  c.depth--;
  if(result) result = Expr(c, PREC_COND, t2);
  Patch(c, end_chain, c.here);
  // Types of the branches must match
  if(result)
  {
    if(IsNumeric(t1) && IsNumeric(t2)) type = ((t1 == T_CHAR) && (t2 == T_CHAR)) ? T_CHAR : T_INT;
    else if(t1 == t2) type = t1;
    else if((t1 == T_VOID) || (t2 == T_VOID)) result = Error(c, ERR_VOID);
    else result = Error(c, ERR_MISMATCH);
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Unary   ******************************************************
// *****************************************************************************
bool LittleC::Unary(Ctx& c, uint8_t min_prec, uint8_t& type)
{
  // Nesting: a prefix operator recurses, an operand doesn't
  bool prefix = (c.tok == TK_MINUS) || (c.tok == TK_PLUS) || (c.tok == TK_NOT);
  bool result = prefix ? Enter(c) : true;
  if(result)
  {
    uint8_t tok = c.tok;
    if(tok == TK_MINUS)
    {
      result = Next(c);
      if(result && (c.tok == TK_NUMBER))
      {
        // Negative constant
        result = EmitPush(c, Wrap(0u - (uint32_t)c.value));
        if(result) result = Next(c);
      }
      else
      {
        if(result) result = Unary(c, PREC_UNARY, type);
        if(result) result = Numeric(c, type);
        if(result) result = EmitOp(c, OP_NEG, 0);
      }
      type = T_INT;
    }
    else if((tok == TK_PLUS) || (tok == TK_NOT))
    {
      result = Next(c);
      if(result) result = Unary(c, PREC_UNARY, type);
      if(result) result = Numeric(c, type);
      if(result && (tok == TK_NOT)) result = EmitOp(c, OP_NOT, 0);
      type = T_INT;
    }
    else if((tok == TK_INC) || (tok == TK_DEC))
    {
      // Prefix ++/--: a variable
      result = Next(c);
      uint32_t name = c.tok_start;
      if(result && (c.tok != TK_IDENT)) result = Error(c, ERR_NOT_VAR);
      if(result) result = Next(c);
      bool global = false;
      uint32_t idx = 0u;
      if(result) result = FindVariable(c, name, global, type, idx);
      uint8_t flags = (uint8_t)((global ? INC_GLOBAL : 0u) | ((type == T_CHAR) ? INC_CHAR : 0u) | ((tok == TK_DEC) ? INC_DEC : 0u));
      if(result) result = EmitOp(c, OP_INC, 1, flags);
      if(result) result = Emit(c, (uint8_t)idx);
    }
    else
    {
      result = Primary(c, min_prec, type);
    }
  }
  if(prefix) c.nest--;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Primary   ****************************************************
// *****************************************************************************
bool LittleC::Primary(Ctx& c, uint8_t min_prec, uint8_t& type)
{
  bool result = true;
  switch(c.tok)
  {
    case TK_NUMBER:
      type = T_INT;
      result = EmitPush(c, c.value);
      if(result) result = Next(c);
      break;
    case TK_CHARCONST:
      type = T_CHAR;
      result = EmitPush(c, c.value);
      if(result) result = Next(c);
      break;
    case TK_STRING:
      // Value is the text offset of the literal
      type = T_STR;
      result = EmitOp(c, OP_PUSHS, 1);
      if(result) result = EmitAddr(c, c.tok_start);
      if(result) result = Next(c);
      break;
    case TK_LPAREN:
      result = Next(c);
      if(result) result = Expr(c, PREC_COMMA, type);
      if(result) result = Expect(c, TK_RPAREN, ERR_PAREN);
      break;
    case TK_IDENT:
    {
      uint32_t name = c.tok_start;
      result = Next(c);
      if(result && (c.tok == TK_LPAREN)) result = Call(c, name, type);
      else if(result) result = Variable(c, name, min_prec, type);
      break;
    }
    default:
      result = Error(c, ERR_SYNTAX);
      break;
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Variable   ***************************************************
// *****************************************************************************
// * Load, assignment or postfix ++/--. Assignment only if min_prec allows it.
bool LittleC::Variable(Ctx& c, uint32_t name, uint8_t min_prec, uint8_t& type)
{
  bool global = false;
  uint32_t idx = 0u;
  bool result = FindVariable(c, name, global, type, idx);
  uint8_t load = global ? OP_LDG : OP_LDL;
  uint8_t store = global ? ((type == T_CHAR) ? OP_STGC : OP_STG) : ((type == T_CHAR) ? OP_STLC : OP_STL);
  if(result && (c.tok >= TK_ASSIGN) && (c.tok <= TK_MOD_ASSIGN) && (min_prec <= PREC_ASSIGN))
  {
    // Assignment, compound one loads the variable first
    uint8_t op = OPERATORS[c.tok - TK_COMMA].op;
    uint8_t rtype = T_VOID;
    result = Next(c);
    if(result && (op != OP_HALT)) result = EmitOp(c, load, 1, (uint8_t)idx);
    if(result) result = Expr(c, PREC_ASSIGN, rtype);
    if(result) result = Numeric(c, rtype);
    if(result && (op != OP_HALT)) result = EmitOp(c, op, -1);
    if(result) result = EmitOp(c, store, 0, (uint8_t)idx);
  }
  else if(result && ((c.tok == TK_INC) || (c.tok == TK_DEC)))
  {
    // Postfix ++/--
    uint8_t flags = (uint8_t)(INC_POST | (global ? INC_GLOBAL : 0u) | ((type == T_CHAR) ? INC_CHAR : 0u) | ((c.tok == TK_DEC) ? INC_DEC : 0u));
    result = EmitOp(c, OP_INC, 1, flags);
    if(result) result = Emit(c, (uint8_t)idx);
    if(result) result = Next(c);
  }
  else if(result)
  {
    // Value
    result = EmitOp(c, load, 1, (uint8_t)idx);
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Call   *******************************************************
// *****************************************************************************
bool LittleC::Call(Ctx& c, uint32_t name, uint8_t& type)
{
  // Nesting: arguments are expressions inside the call
  bool result = Enter(c);
  uint32_t count = 0u;
  // Built-in, host or user function
  uint32_t builtin = Builtin(name);
  uint32_t idx = 0u;
  while((idx < host_cnt) && !NameIs(name, host[idx].name)) idx++;
  bool is_host = (builtin == BUILTINS_CNT) && (idx < host_cnt);
  if(!result)
  {
    ; // Too deep
  }
  else if(builtin < BUILTINS_CNT)
  {
    // Built-in: its row tells everything
    uint8_t kind = BUILTINS[builtin].kind;
    uint8_t op = BUILTINS[builtin].op;
    type = BUILTINS[builtin].type;
    result = Arguments(c, kind, count);
    if(result && (BUILTINS[builtin].args != ANY_ARGS) && ((int)count != BUILTINS[builtin].args)) result = Error(c, ERR_PARAM);
    // Arguments are replaced by the result; typed ones take two slots each
    if(result && (op != NO_OP) && (kind == ARGS_TYPED)) result = EmitOp(c, op, 1 - 2 * (int)count, (uint8_t)count);
    else if(result && (op != NO_OP)) result = EmitOp(c, op, 1 - (int)count);
  }
  else if(is_host)
  {
    // Host function: its description tells the arguments and the result. A
    // string can't be a result: the host can't make one.
    const HostFunctionDesc& f = host[idx];
    bool valid = (f.kind <= ARGS_STRING) && (f.type != T_STR) && (f.type <= T_FP9);
    type = f.type;
    if(!valid) result = Error(c, ERR_PARAM);
    if(result) result = Arguments(c, f.kind, count);
    if(result && (f.args != ANY_ARGS) && ((int)count != f.args)) result = Error(c, ERR_PARAM);
    if(result && (idx > MAX_INDEX)) result = Error(c, ERR_HOSTS);
    // Arguments are replaced by the result; typed ones take two slots each
    int slots = (f.kind == ARGS_TYPED) ? 2 * (int)count : (int)count;
    if(result) result = EmitOp(c, OP_CALLH, 1 - slots, (uint8_t)idx);
    if(result) result = Emit(c, (uint8_t)count);
  }
  else
  {
    // User function: known only when compiling
    type = T_INT;
    idx = 0u;
    if(c.pass == PASS_COMPILE)
    {
      while((idx < functions_cnt) && !NameEq(name, functions[idx].name)) idx++;
      if(idx == functions_cnt) result = Error(c, ERR_FUNC_UNDEF);
      else type = functions[idx].type;
    }
    if(result) result = Arguments(c, ARGS_VALUES, count);
    if(result && (c.pass == PASS_COMPILE) && (count != functions[idx].args)) result = Error(c, ERR_PARAM);
    if(result) result = EmitOp(c, OP_CALL, 1 - (int)count, (uint8_t)idx);
    if(result) result = Emit(c, (uint8_t)count);
  }
  c.nest--;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Arguments   **************************************************
// *****************************************************************************
// * Arguments up to ')', counted. ARGS_TYPED: each value is followed by its
// * type, so print() knows how to print it.
bool LittleC::Arguments(Ctx& c, uint8_t kind, uint32_t& count)
{
  count = 0u;
  bool result = Next(c);
  bool more = result && (c.tok != TK_RPAREN);
  while(result && more)
  {
    uint8_t type = T_VOID;
    result = Expr(c, PREC_ASSIGN, type);
    if(result && (kind == ARGS_VALUES))
    {
      result = Numeric(c, type);
    }
    else if(result && (kind == ARGS_STRING))
    {
      if(type != T_STR) result = Error(c, ERR_PARAM);
    }
    else if(result)
    {
      if(type == T_VOID) result = Error(c, ERR_VOID);
      if(result) result = EmitPush(c, type);
    }
    // Count must fit an operand
    count++;
    if(result && (count > MAX_INDEX)) result = Error(c, ERR_TOO_MANY);
    if(result && (c.tok == TK_COMMA)) result = Next(c);
    else more = false;
  }
  if(result) result = Expect(c, TK_RPAREN, ERR_PAREN);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: ConstExpr   **************************************************
// *****************************************************************************
// * Constant expression of a case label: numbers, character constants and
// * operators, evaluated by the compiler
bool LittleC::ConstExpr(Ctx& c, uint8_t min_prec, int& value)
{
  // Nesting
  bool result = Enter(c);
  // Operand
  if(result)
  {
    uint8_t tok = c.tok;
    if((tok == TK_MINUS) || (tok == TK_PLUS) || (tok == TK_NOT))
    {
      result = Next(c);
      if(result) result = ConstExpr(c, PREC_UNARY, value);
      if(tok == TK_MINUS) value = Wrap(0u - (uint32_t)value);
      if(tok == TK_NOT) value = (value == 0);
    }
    else if(tok == TK_LPAREN)
    {
      result = Next(c);
      if(result) result = ConstExpr(c, PREC_COND, value);
      if(result) result = Expect(c, TK_RPAREN, ERR_PAREN);
    }
    else if((tok == TK_NUMBER) || (tok == TK_CHARCONST))
    {
      value = c.value;
      result = Next(c);
    }
    else
    {
      result = Error(c, ERR_SYNTAX);
    }
  }
  // Operators: no comma and no assignment
  while(result && (c.tok >= TK_QUESTION) && (c.tok <= TK_PERCENT) && (OPERATORS[c.tok - TK_COMMA].prec >= min_prec))
  {
    uint8_t tok = c.tok;
    uint8_t prec = OPERATORS[tok - TK_COMMA].prec;
    int right = 0;
    result = Next(c);
    if(tok == TK_QUESTION)
    {
      int other = 0;
      if(result) result = ConstExpr(c, PREC_COND, right);
      if(result) result = Expect(c, TK_COLON, ERR_COLON);
      if(result) result = ConstExpr(c, PREC_COND, other);
      value = (value != 0) ? right : other;
    }
    else
    {
      if(result) result = ConstExpr(c, prec + 1u, right);
      if(result && !Calc(OPERATORS[tok - TK_COMMA].op, value, right, value)) result = Error(c, ERR_DIV_ZERO);
    }
  }
  c.nest--;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: FindVariable   ***********************************************
// *****************************************************************************
// * Locals first, innermost first, then globals. Counting doesn't know names:
// * every size is the same, so any answer will do.
bool LittleC::FindVariable(Ctx& c, uint32_t name, bool& global, uint8_t& type, uint32_t& index)
{
  bool result = true;
  global = true;
  type = T_INT;
  index = 0u;
  if(c.pass == PASS_COMPILE)
  {
    bool found = false;
    // Locals
    Local* table = (Local*)stack;
    for(uint32_t i = c.scope; (i > 0u) && !found; i--)
    {
      if(NameEq(name, table[i - 1u].name))
      {
        global = false;
        type = table[i - 1u].type;
        index = table[i - 1u].slot;
        found = true;
      }
    }
    // Globals declared so far
    for(uint32_t i = c.globals; (i > 0u) && !found; i--)
    {
      if(NameEq(name, globals_tab[i - 1u].name))
      {
        type = globals_tab[i - 1u].type;
        index = i - 1u;
        found = true;
      }
    }
    if(!found) result = Error(c, ERR_NOT_VAR);
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Numeric   ****************************************************
// *****************************************************************************
// * Value must be int or char
bool LittleC::Numeric(Ctx& c, uint8_t type)
{
  bool result = true;
  if(type == T_VOID) result = Error(c, ERR_VOID);
  else if(!IsNumeric(type)) result = Error(c, ERR_MISMATCH);
  else result = true;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Expect   *****************************************************
// *****************************************************************************
bool LittleC::Expect(Ctx& c, uint8_t tok, const char* error)
{
  bool result = true;
  if(c.tok == tok) result = Next(c);
  else result = Error(c, error);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Enter   ******************************************************
// *****************************************************************************
// * One more level of nesting, the caller decrements c.nest when done
bool LittleC::Enter(Ctx& c)
{
  bool result = true;
  c.nest++;
  if(c.nest > LITTLEC_NEST_DEPTH_MAX) result = Error(c, ERR_NEST);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Builtin   ****************************************************
// *****************************************************************************
uint32_t LittleC::Builtin(uint32_t name)
{
  // Index in BUILTINS, BUILTINS_CNT - not a built-in
  uint32_t result = 0u;
  while((result < BUILTINS_CNT) && !NameIs(name, BUILTINS[result].name)) result++;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Emit   *******************************************************
// *****************************************************************************
// * One byte of bytecode. PASS_LOCATE stops at the address it looks for.
bool LittleC::Emit(Ctx& c, uint8_t byte)
{
  bool result = true;
  if((c.pass == PASS_LOCATE) && (c.here == c.locate))
  {
    // Found: the previous token is where the instruction comes from
    c.located = true;
    c.locate_pos = c.prev_end;
    result = false;
  }
  else if(c.here >= NO_ADDR)
  {
    result = Error(c, ERR_COMPILED);
  }
  else if((c.pass == PASS_COMPILE) && (c.here >= code_size))
  {
    // Text changed after CalculateRequiredSize()
    SetError(ERR_CHANGED, NO_POS);
    result = false;
  }
  else
  {
    if(c.pass == PASS_COMPILE) code[c.here] = byte;
    c.here++;
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: EmitOp   *****************************************************
// *****************************************************************************
// * Opcode and its effect on the expression stack
bool LittleC::EmitOp(Ctx& c, uint8_t op, int effect)
{
  bool result = Emit(c, op);
  // Depth and the most of it
  c.depth += effect;
  if(c.in_func)
  {
    if(c.depth > c.depth_max) c.depth_max = c.depth;
  }
  else
  {
    if(c.depth > c.top_max) c.top_max = c.depth;
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: EmitOp   *****************************************************
// *****************************************************************************
// * Opcode with an 8 bit operand
bool LittleC::EmitOp(Ctx& c, uint8_t op, int effect, uint8_t operand)
{
  bool result = EmitOp(c, op, effect);
  if(result) result = Emit(c, operand);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: EmitAddr   ***************************************************
// *****************************************************************************
bool LittleC::EmitAddr(Ctx& c, uint32_t addr)
{
  // Bytes of the address
  Addr value = (Addr)addr;
  uint8_t bytes[sizeof(Addr)];
  memcpy(bytes, &value, sizeof(bytes));
  // Emit them
  bool result = true;
  for(uint32_t i = 0u; result && (i < sizeof(Addr)); i++) result = Emit(c, bytes[i]);
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: EmitJump   ***************************************************
// *****************************************************************************
// * Forward jump: its operand links to the previous jump of the chain until
// * Patch() writes the target into all of them
bool LittleC::EmitJump(Ctx& c, uint8_t op, int effect, uint32_t& chain)
{
  bool result = EmitOp(c, op, effect);
  uint32_t pos = c.here;
  if(result) result = EmitAddr(c, chain);
  if(result) chain = pos;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: EmitPush   ***************************************************
// *****************************************************************************
// * Constant in the smallest form
bool LittleC::EmitPush(Ctx& c, int value)
{
  bool result = true;
  if((value >= -128) && (value <= 127))
  {
    result = EmitOp(c, OP_PUSH8, 1, (uint8_t)(value & 0xFF));
  }
  else
  {
    // 16 or 32 bits
    uint32_t size = ((value >= -32768) && (value <= 32767)) ? 2u : 4u;
    uint8_t bytes[4u];
    if(size == 2u)
    {
      int16_t v = (int16_t)value;
      memcpy(bytes, &v, sizeof(v));
    }
    else
    {
      int32_t v = value;
      memcpy(bytes, &v, sizeof(v));
    }
    result = EmitOp(c, (size == 2u) ? OP_PUSH16 : OP_PUSH32, 1);
    for(uint32_t i = 0u; result && (i < size); i++) result = Emit(c, bytes[i]);
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Patch   ******************************************************
// *****************************************************************************
// * Writes target into every jump of the chain
void LittleC::Patch(Ctx& c, uint32_t chain, uint32_t target)
{
  if(c.pass == PASS_COMPILE)
  {
    Addr value = (Addr)target;
    // Operands are inside the bytecode written so far
    while((chain != NO_ADDR) && (chain + sizeof(Addr) <= c.here))
    {
      uint32_t next = ReadAddr(&code[chain]);
      memcpy(&code[chain], &value, sizeof(value));
      chain = next;
    }
  }
}

// *****************************************************************************
// ***   Private: Next   *******************************************************
// *****************************************************************************
// * Next token
bool LittleC::Next(Ctx& c)
{
  bool result = true;
  c.prev_end = c.pos;
  uint32_t pos = c.pos;
  // Skip blanks and comments
  bool skip = true;
  while(skip)
  {
    char ch = At(pos);
    if((ch == ' ') || (ch == '\t') || (ch == '\n') || (ch == '\r'))
    {
      pos++;
    }
    else if((ch == '/') && (At(pos + 1u) == '/'))
    {
      // To the end of the line
      while((At(pos) != '\0') && (At(pos) != '\n') && (At(pos) != '\r')) pos++;
    }
    else if((ch == '/') && (At(pos + 1u) == '*'))
    {
      // To "*/"
      uint32_t start = pos;
      pos += 2u;
      while((At(pos) != '\0') && !((At(pos) == '*') && (At(pos + 1u) == '/'))) pos++;
      if(At(pos) == '\0')
      {
        c.pos = start + 2u;
        SetError(ERR_COMMENT, c.pos);
        result = false;
        skip = false;
      }
      else
      {
        pos += 2u;
      }
    }
    else
    {
      skip = false;
    }
  }
  // Token
  if(result)
  {
    c.tok_start = pos;
    char ch = At(pos);
    if(ch == '\0')
    {
      c.tok = TK_END;
      c.pos = pos;
    }
    else if(IsDigit(ch))
    {
      result = Number(c);
    }
    else if(IsNameChar(ch))
    {
      // Name or keyword: keywords start with a lowercase letter
      c.tok = TK_IDENT;
      c.pos = pos + NameLen(pos);
      for(uint32_t i = 0u; (i < sizeof(KEYWORDS) / sizeof(KEYWORDS[0])) && (ch >= 'a'); i++)
      {
        if((KEYWORDS[i][0] == ch) && NameIs(pos, KEYWORDS[i])) c.tok = (uint8_t)(TK_VOID + i);
      }
    }
    else if((ch == '\'') || (ch == '"'))
    {
      result = Literal(c, ch);
    }
    else
    {
      // Operator: the longest one
      char ch2 = At(pos + 1u);
      uint8_t tok = TK_END;
      uint32_t len = 1u;
      const char* error = nullptr;
      switch(ch)
      {
        case '+': if(ch2 == '+') tok = TK_INC; else if(ch2 == '=') tok = TK_ADD_ASSIGN; else tok = TK_PLUS; break;
        case '-': if(ch2 == '-') tok = TK_DEC; else if(ch2 == '=') tok = TK_SUB_ASSIGN; else tok = TK_MINUS; break;
        case '*': tok = (ch2 == '=') ? TK_MUL_ASSIGN : TK_STAR; break;
        case '/': tok = (ch2 == '=') ? TK_DIV_ASSIGN : TK_SLASH; break;
        case '%': tok = (ch2 == '=') ? TK_MOD_ASSIGN : TK_PERCENT; break;
        case '=': tok = (ch2 == '=') ? TK_EQ : TK_ASSIGN; break;
        case '!': tok = (ch2 == '=') ? TK_NE : TK_NOT; break;
        case '<': if(ch2 == '<') error = ERR_BIT_OP; else tok = (ch2 == '=') ? TK_LE : TK_LT; break;
        case '>': if(ch2 == '>') error = ERR_BIT_OP; else tok = (ch2 == '=') ? TK_GE : TK_GT; break;
        case '&': if(ch2 == '&') tok = TK_AND; else error = ERR_BIT_OP; break;
        case '|': if(ch2 == '|') tok = TK_OR; else error = ERR_BIT_OP; break;
        case '^': error = ERR_BIT_OP; break;
        case '~': error = ERR_BIT_OP; break;
        case '?': tok = TK_QUESTION; break;
        case ':': tok = TK_COLON; break;
        case ',': tok = TK_COMMA; break;
        case '(': tok = TK_LPAREN; break;
        case ')': tok = TK_RPAREN; break;
        case '{': tok = TK_LBRACE; break;
        case '}': tok = TK_RBRACE; break;
        case ';': tok = TK_SEMI; break;
        case '#':
        {
          // Only blanks before it on its line
          tok = TK_HASH;
          uint32_t i = pos;
          while((i > 0u) && ((At(i - 1u) == ' ') || (At(i - 1u) == '\t'))) i--;
          if((i > 0u) && (At(i - 1u) != '\n') && (At(i - 1u) != '\r')) error = ERR_DIR_LINE;
          break;
        }
        default: error = ERR_SYNTAX; break;
      }
      // Two character operators
      if((tok == TK_INC) || (tok == TK_DEC) || ((tok >= TK_ADD_ASSIGN) && (tok <= TK_MOD_ASSIGN)) ||
         (tok == TK_EQ) || (tok == TK_NE) || (tok == TK_LE) || (tok == TK_GE) || (tok == TK_AND) || (tok == TK_OR))
      {
        len = 2u;
      }
      c.pos = pos + len;
      if(error != nullptr)
      {
        SetError(error, c.pos);
        result = false;
      }
      c.tok = tok;
    }
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Number   *****************************************************
// *****************************************************************************
// * Decimal or hexadecimal(0x) number, a leading zero is still decimal
bool LittleC::Number(Ctx& c)
{
  bool result = true;
  uint32_t pos = c.tok_start;
  uint32_t value = 0u;
  bool overflow = false;
  if((At(pos) == '0') && ((At(pos + 1u) == 'x') || (At(pos + 1u) == 'X')))
  {
    // Hexadecimal: at least one digit
    pos += 2u;
    uint32_t digits = 0u;
    bool more = true;
    while(more)
    {
      char ch = At(pos);
      uint32_t digit = 0u;
      if(IsDigit(ch)) digit = (uint32_t)(ch - '0');
      else if((ch >= 'a') && (ch <= 'f')) digit = (uint32_t)(ch - 'a' + 10);
      else if((ch >= 'A') && (ch <= 'F')) digit = (uint32_t)(ch - 'A' + 10);
      else more = false;
      if(more)
      {
        if(value > 0x07FFFFFFu) overflow = true;
        value = value * 16u + digit;
        digits++;
        pos++;
      }
    }
    if(digits == 0u) result = false;
  }
  else
  {
    // Decimal
    while(IsDigit(At(pos)))
    {
      uint32_t digit = (uint32_t)(At(pos) - '0');
      if(value > (0x7FFFFFFFu - digit) / 10u) overflow = true;
      value = value * 10u + digit;
      pos++;
    }
  }
  c.pos = pos;
  // Must fit int and not run into a name
  if(result && IsNameChar(At(pos))) result = false;
  if(!result)
  {
    SetError(ERR_SYNTAX, c.pos);
  }
  else if(overflow || (value > 0x7FFFFFFFu))
  {
    SetError(ERR_NUMBER, c.pos);
    result = false;
  }
  else
  {
    c.tok = TK_NUMBER;
    c.value = (int)value;
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Literal   ****************************************************
// *****************************************************************************
// * Character constant or string literal: checked here, decoded when used
bool LittleC::Literal(Ctx& c, char quote)
{
  bool result = true;
  const char* error = nullptr;
  uint32_t pos = c.tok_start + 1u;
  if(quote == '\'')
  {
    // One character or one escape
    int value = 0;
    char ch = At(pos);
    if(ch == '\'') error = ERR_SYNTAX;
    else if((ch == '\0') || (ch == '\n') || (ch == '\r')) error = ERR_QUOTE;
    else if(ch == '\\')
    {
      if(!Escape(pos, value)) error = ERR_ESCAPE;
    }
    else
    {
      value = ch;
      pos++;
    }
    if((error == nullptr) && (At(pos) != '\'')) error = ERR_QUOTE;
    c.tok = TK_CHARCONST;
    c.value = ToChar(value);
  }
  else
  {
    // Up to the closing quote on the same line
    while((error == nullptr) && (At(pos) != '"'))
    {
      char ch = At(pos);
      int value = 0;
      if((ch == '\0') || (ch == '\n') || (ch == '\r')) error = ERR_QUOTE;
      else if(ch == '\\')
      {
        if(!Escape(pos, value)) error = ERR_ESCAPE;
      }
      else pos++;
    }
    c.tok = TK_STRING;
  }
  // After the closing quote
  c.pos = pos + 1u;
  if(error != nullptr)
  {
    c.pos = pos;
    SetError(error, pos);
    result = false;
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: Escape   *****************************************************
// *****************************************************************************
// * pos is at the backslash, it moves past the escape
bool LittleC::Escape(uint32_t& pos, int& value)
{
  bool result = true;
  switch(At(pos + 1u))
  {
    case 'n': value = '\n'; break;
    case 'r': value = '\r'; break;
    case 't': value = '\t'; break;
    case '\\': value = '\\'; break;
    case '"': value = '"'; break;
    case '\'': value = '\''; break;
    default: result = false; break;
  }
  if(result) pos += 2u;
  else pos++;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: At   *********************************************************
// *****************************************************************************
// * Character of the text, '\0' past its end
char LittleC::At(uint32_t pos)
{
  return (pos < text_size) ? text[pos] : '\0';
}

// *****************************************************************************
// ***   Private: NameLen   ****************************************************
// *****************************************************************************
uint32_t LittleC::NameLen(uint32_t pos)
{
  uint32_t len = 0u;
  while(IsNameChar(At(pos + len))) len++;
  // Return length
  return len;
}

// *****************************************************************************
// ***   Private: NameEq   *****************************************************
// *****************************************************************************
// * Two names in the text are the same
bool LittleC::NameEq(uint32_t a, uint32_t b)
{
  // Up to the first difference
  uint32_t i = 0u;
  while(IsNameChar(At(a + i)) && (At(a + i) == At(b + i))) i++;
  // Both names end there
  return !IsNameChar(At(a + i)) && !IsNameChar(At(b + i));
}

// *****************************************************************************
// ***   Private: NameIs   *****************************************************
// *****************************************************************************
// * Name in the text is the string
bool LittleC::NameIs(uint32_t a, const char* str)
{
  // Up to the first difference
  uint32_t i = 0u;
  while((str[i] != '\0') && (At(a + i) == str[i])) i++;
  // String and name end there
  return (str[i] == '\0') && !IsNameChar(At(a + i));
}

// *****************************************************************************
// ***   Private: Run   ********************************************************
// *****************************************************************************
// * Runs bytecode from pc with the stack at sp and the frame at fp until
// * OP_HALT. limit: instructions that must not run out(initializers,
// * resets), it overrides the slice. 0 - the slice decides: when it is used
// * up the run pauses before the next instruction. false - error.
bool LittleC::Run(uint32_t pc, int* sp, int* fp, uint32_t slice, uint32_t limit)
{
  const char* error = nullptr;
  uint32_t op_pc = pc;
  // End of the stack
  int* end = stack + stack_size / sizeof(int);
  // Start of a slice in clock ticks
  uint32_t start = ((clock != nullptr) && (slice != 0u)) ? clock() : 0u;
  // Instructions until the next check: the limit, the slice or the clock check
  uint32_t steps = 0u;
  if(limit != 0u) steps = limit;
  else if(slice == 0u) steps = NO_LIMIT;
  else if(clock != nullptr) steps = LITTLEC_CLOCK_CHECK;
  else steps = slice;
  // Execution
  bool run = true;
  bool pause = false;
  while(run)
  {
    op_pc = pc;
    // The only check of the budget: when the steps are over, go on, pause
    // before this instruction or stop
    if(steps == 0u)
    {
      if(limit != 0u)
      {
        error = ERR_LIMIT;
      }
      else if(slice == 0u)
      {
        steps = NO_LIMIT;
      }
      // Unsigned difference survives the clock wrapping around
      else if((clock != nullptr) && ((clock() - start) < slice))
      {
        steps = LITTLEC_CLOCK_CHECK;
      }
      else
      {
        pause = true;
      }
      // Nothing more: error or pause
      if(steps == 0u) break;
    }
    steps--;
    uint8_t op = code[pc];
    pc++;
    switch(op)
    {
      case OP_HALT:
        run = false;
        break;
      case OP_PUSH8:
        *sp = ToChar(code[pc]);
        sp++;
        pc++;
        break;
      case OP_PUSH16:
      {
        int16_t v;
        memcpy(&v, &code[pc], sizeof(v));
        *sp = v;
        sp++;
        pc += 2u;
        break;
      }
      case OP_PUSH32:
        *sp = ReadInt(&code[pc]);
        sp++;
        pc += 4u;
        break;
      case OP_PUSHS:
        *sp = (int)ReadAddr(&code[pc]);
        sp++;
        pc += sizeof(Addr);
        break;
      case OP_POP:
        sp--;
        break;
      case OP_LDL:
        *sp = fp[code[pc]];
        sp++;
        pc++;
        break;
      case OP_LDG:
        *sp = globals[code[pc]];
        sp++;
        pc++;
        break;
      case OP_STL:
        fp[code[pc]] = sp[-1];
        pc++;
        break;
      case OP_STLC:
        sp[-1] = ToChar(sp[-1]);
        fp[code[pc]] = sp[-1];
        pc++;
        break;
      case OP_STG:
        globals[code[pc]] = sp[-1];
        pc++;
        break;
      case OP_STGC:
        sp[-1] = ToChar(sp[-1]);
        globals[code[pc]] = sp[-1];
        pc++;
        break;
      case OP_INC:
      {
        // Variable
        uint8_t flags = code[pc];
        int* var = ((flags & INC_GLOBAL) != 0u) ? &globals[code[pc + 1u]] : &fp[code[pc + 1u]];
        pc += 2u;
        // New value
        int old = *var;
        int value = Wrap((uint32_t)old + (((flags & INC_DEC) != 0u) ? 0xFFFFFFFFu : 1u));
        if((flags & INC_CHAR) != 0u) value = ToChar(value);
        *var = value;
        // Postfix gives the old value
        *sp = ((flags & INC_POST) != 0u) ? old : value;
        sp++;
        break;
      }
      case OP_ZL:
        fp[code[pc]] = 0;
        pc++;
        break;
      case OP_CHL:
        fp[code[pc]] = ToChar(fp[code[pc]]);
        pc++;
        break;
      case OP_CHR:
        sp[-1] = ToChar(sp[-1]);
        break;
      case OP_ADD:
        sp--;
        sp[-1] = Wrap((uint32_t)sp[-1] + (uint32_t)sp[0]);
        break;
      case OP_SUB:
        sp--;
        sp[-1] = Wrap((uint32_t)sp[-1] - (uint32_t)sp[0]);
        break;
      case OP_MUL:
        sp--;
        sp[-1] = Wrap((uint32_t)sp[-1] * (uint32_t)sp[0]);
        break;
      case OP_DIV:
      case OP_MOD:
        sp--;
        if(!Calc(op, sp[-1], sp[0], sp[-1]))
        {
          error = ERR_DIV_ZERO;
          run = false;
        }
        break;
      case OP_EQ:
        sp--;
        sp[-1] = (sp[-1] == sp[0]);
        break;
      case OP_NE:
        sp--;
        sp[-1] = (sp[-1] != sp[0]);
        break;
      case OP_LT:
        sp--;
        sp[-1] = (sp[-1] < sp[0]);
        break;
      case OP_LE:
        sp--;
        sp[-1] = (sp[-1] <= sp[0]);
        break;
      case OP_GT:
        sp--;
        sp[-1] = (sp[-1] > sp[0]);
        break;
      case OP_GE:
        sp--;
        sp[-1] = (sp[-1] >= sp[0]);
        break;
      case OP_NEG:
        sp[-1] = Wrap(0u - (uint32_t)sp[-1]);
        break;
      case OP_NOT:
        sp[-1] = (sp[-1] == 0);
        break;
      case OP_BOOL:
        sp[-1] = (sp[-1] != 0);
        break;
      case OP_JMP:
        pc = ReadAddr(&code[pc]);
        break;
      case OP_JZ:
        sp--;
        if(*sp == 0) pc = ReadAddr(&code[pc]);
        else pc += sizeof(Addr);
        break;
      case OP_JNZ:
        sp--;
        if(*sp != 0) pc = ReadAddr(&code[pc]);
        else pc += sizeof(Addr);
        break;
      case OP_ANDJ:
        if(sp[-1] == 0)
        {
          pc = ReadAddr(&code[pc]);
        }
        else
        {
          sp--;
          pc += sizeof(Addr);
        }
        break;
      case OP_ORJ:
        if(sp[-1] != 0)
        {
          sp[-1] = 1;
          pc = ReadAddr(&code[pc]);
        }
        else
        {
          sp--;
          pc += sizeof(Addr);
        }
        break;
      case OP_CASENE:
        if(sp[-1] != ReadInt(&code[pc])) pc = ReadAddr(&code[pc + 4u]);
        else pc += 4u + sizeof(Addr);
        break;
      case OP_ENTER:
        // Locals are zeroed by their declarations
        sp += code[pc];
        pc++;
        break;
      case OP_CALL:
      {
        uint32_t idx = code[pc];
        uint32_t args = code[pc + 1u];
        pc += 2u;
        // Frame of the function from its arguments on must fit the stack
        if((uint32_t)(end - (sp - args)) < functions[idx].frame)
        {
          error = ERR_STACK;
          run = false;
        }
        else
        {
          // Header after the arguments: return address and caller's frame
          int* frame = sp - args;
          sp[0] = (int)pc;
          sp[1] = (int)(fp - stack);
          sp += FRAME_HEADER;
          fp = frame;
          pc = functions[idx].addr;
        }
        break;
      }
      case OP_CALLH:
      {
        const HostFunctionDesc& f = host[code[pc]];
        uint32_t args = code[pc + 1u];
        pc += 2u;
        // Arguments are on the stack, typed ones take two slots each
        sp -= (f.kind == ARGS_TYPED) ? 2u * args : args;
        int ret = 0;
        if(!f.func(host_obj, sp, (int)args, ret))
        {
          error = ERR_FAILED;
          run = false;
        }
        // Result by its type
        if(f.type == T_CHAR) ret = ToChar(ret);
        if(f.type == T_VOID) ret = 0;
        *sp = ret;
        sp++;
        break;
      }
      case OP_RET:
      {
        uint32_t args = code[pc];
        int value = sp[-1];
        // Header of the frame
        pc = (uint32_t)fp[args];
        int* caller = stack + fp[args + 1u];
        // Arguments are replaced by the value
        sp = fp;
        *sp = value;
        sp++;
        fp = caller;
        break;
      }
      case OP_PRINT:
      case OP_PRINTLN:
      {
        uint32_t count = code[pc];
        pc++;
        // Arguments in order: value, type
        sp -= 2u * count;
        bool ok = true;
        for(uint32_t i = 0u; ok && (i < count); i++)
        {
          int value = sp[2u * i];
          int type = sp[2u * i + 1u];
          if(type == T_INT) ok = Output("%d", value);
          else if(type == T_CHAR) ok = Output("%c", value & 0xFF);
          else if(type == T_STR) ok = PrintString((uint32_t)value);
          else ok = PrintFixed(value, (uint32_t)(type - T_INT));
        }
        if(ok && (op == OP_PRINTLN)) ok = Output("\n");
        // Void result
        *sp = 0;
        sp++;
        if(!ok)
        {
          error = ERR_OUTPUT;
          run = false;
        }
        break;
      }
      case OP_PUTS:
        if(!PrintString((uint32_t)sp[-1]) || !Output("\n"))
        {
          error = ERR_OUTPUT;
          run = false;
        }
        // Void result
        sp[-1] = 0;
        break;
      case OP_PUTCH:
        if(!Output("%c", sp[-1] & 0xFF))
        {
          error = ERR_OUTPUT;
          run = false;
        }
        break;
      case OP_ABS:
        if(sp[-1] < 0) sp[-1] = Wrap(0u - (uint32_t)sp[-1]);
        break;
      case OP_SQRT:
      {
        // Integer square root, bit by bit
        uint32_t value = (sp[-1] > 0) ? (uint32_t)sp[-1] : 0u;
        uint32_t root = 0u;
        uint32_t bit = 1u << 30;
        while(bit > value) bit >>= 2;
        while(bit != 0u)
        {
          if(value >= root + bit)
          {
            value -= root + bit;
            root = (root >> 1) + bit;
          }
          else
          {
            root >>= 1;
          }
          bit >>= 2;
        }
        sp[-1] = (int)root;
        break;
      }
      case OP_MULDIV:
        sp -= 2;
        if(sp[1] == 0)
        {
          error = ERR_DIV_ZERO;
          run = false;
        }
        else if(!MulDiv(sp[-1], sp[0], sp[1], sp[-1]))
        {
          error = ERR_RANGE;
          run = false;
        }
        else
        {
          ; // Nothing to do - MISRA rule
        }
        break;
      case OP_HYPOT:
        sp--;
        if(!Hypot(sp[-1], sp[0], sp[-1]))
        {
          error = ERR_RANGE;
          run = false;
        }
        break;
      case OP_SINR:
      case OP_COSR:
        sp--;
        if(!SinCos(sp[-1], sp[0], (op == OP_COSR), sp[-1]))
        {
          error = ERR_RANGE;
          run = false;
        }
        break;
      case OP_ATAN2:
        sp--;
        sp[-1] = Atan2(sp[-1], sp[0]);
        break;
      case OP_MIN:
        sp--;
        if(sp[0] < sp[-1]) sp[-1] = sp[0];
        break;
      case OP_MAX:
        sp--;
        if(sp[0] > sp[-1]) sp[-1] = sp[0];
        break;
      case OP_CLAMP:
        sp -= 2;
        // Limits the wrong way round are a mistake in the script: better to
        // stop than to move to either of them
        if(sp[0] > sp[1])
        {
          error = ERR_CLAMP;
          run = false;
        }
        else if(sp[-1] < sp[0])
        {
          sp[-1] = sp[0];
        }
        else if(sp[-1] > sp[1])
        {
          sp[-1] = sp[1];
        }
        else
        {
          ; // Nothing to do - MISRA rule
        }
        break;
      default:
        // Can't happen with bytecode from the compiler
        error = ERR_BYTECODE;
        run = false;
        break;
    }
  }
  // Paused: goes on with the next instruction
  if(pause)
  {
    run_pc = pc;
    run_sp = sp;
    run_fp = fp;
    running = true;
  }
  // Error with its position in the text
  if(error != nullptr) RuntimeError(error, op_pc);
  // Return result
  return (error == nullptr);
}

// *****************************************************************************
// ***   Private: Output   *****************************************************
// *****************************************************************************
// * Output through the callback, discarded without one
bool LittleC::Output(const char* fmt, ...)
{
  bool result = true;
  if(output != nullptr)
  {
    va_list args;
    va_start(args, fmt);
    result = output(output_obj, fmt, args);
    va_end(args);
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: PrintString   ************************************************
// *****************************************************************************
// * String literal at pos(its opening quote) with escapes decoded, in pieces
// * of LITTLEC_OUTPUT_MAX characters
bool LittleC::PrintString(uint32_t pos)
{
  bool result = true;
  char buf[LITTLEC_OUTPUT_MAX + 1u];
  uint32_t len = 0u;
  pos++;
  while(result && (At(pos) != '"') && (At(pos) != '\0'))
  {
    // Character or escape
    int ch = At(pos);
    if(ch == '\\') Escape(pos, ch);
    else pos++;
    buf[len] = (char)ch;
    len++;
    // Full piece
    if(len == LITTLEC_OUTPUT_MAX)
    {
      buf[len] = '\0';
      result = Output("%s", buf);
      len = 0u;
    }
  }
  // Rest
  if(result && (len > 0u))
  {
    buf[len] = '\0';
    result = Output("%s", buf);
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: PrintFixed   *************************************************
// *****************************************************************************
// * value / 10^decimals with exactly decimals digits after the point
bool LittleC::PrintFixed(int value, uint32_t decimals)
{
  // Magnitude in unsigned: INT_MIN has no positive int
  uint32_t magnitude = (value < 0) ? (0u - (uint32_t)value) : (uint32_t)value;
  uint32_t scaler = POW10[decimals];
  // Sign, integer part, fraction
  return Output("%s%u.%0*u", (value < 0) ? "-" : "", (unsigned int)(magnitude / scaler), (int)decimals, (unsigned int)(magnitude % scaler));
}

// *****************************************************************************
// ***   Private: Error   ******************************************************
// *****************************************************************************
// * Compile error at the current position. The end of the text inside a
// * function means a brace is missing.
bool LittleC::Error(Ctx& c, const char* error)
{
  if(c.pass != PASS_LOCATE)
  {
    SetError((c.in_func && (c.tok == TK_END)) ? ERR_BRACES : error, c.pos);
  }
  // Always false: the caller returns it
  return false;
}

// *****************************************************************************
// ***   Private: RuntimeError   ***********************************************
// *****************************************************************************
// * Error of the instruction at pc: compiling again finds where it comes from
void LittleC::RuntimeError(const char* error, uint32_t pc)
{
  if(error_text == nullptr)
  {
    // Message first: nothing found while locating can replace it
    error_text = error;
    uint32_t pos = pc;
    bool found = CompilePass(PASS_LOCATE, pos);
    SetErrorPos(found ? pos : NO_POS);
  }
}

// *****************************************************************************
// ***   Private: SetError   ***************************************************
// *****************************************************************************
// * Only the first error is kept
void LittleC::SetError(const char* error, uint32_t pos)
{
  if(error_text == nullptr)
  {
    error_text = error;
    SetErrorPos(pos);
  }
}

// *****************************************************************************
// ***   Private: SetErrorPos   ************************************************
// *****************************************************************************
// * Line number, the line after leading blanks and its length up to pos
void LittleC::SetErrorPos(uint32_t pos)
{
  if((pos == NO_POS) || (text == nullptr))
  {
    // No position
    error_line = 0;
    error_line_ptr = nullptr;
    error_line_len = 0;
  }
  else
  {
    if(pos > text_size) pos = text_size;
    // Line and its start: \n, \r\n and \r end a line
    uint32_t line = 1u;
    uint32_t start = 0u;
    for(uint32_t i = 0u; i < pos; i++)
    {
      if((text[i] == '\n') || ((text[i] == '\r') && (At(i + 1u) != '\n')))
      {
        line++;
        start = i + 1u;
      }
    }
    // Skip leading blanks
    while((start < pos) && ((text[start] == ' ') || (text[start] == '\t'))) start++;
    error_line = (int)line;
    error_line_ptr = &text[start];
    error_line_len = (int)(pos - start);
  }
}
