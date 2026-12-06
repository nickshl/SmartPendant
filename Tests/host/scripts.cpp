#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
#include "GrblComm.h"
#include "Little-C.h"

// Interpreter output callback: appends to a string. The 256 byte buffer is
// bigger than one output call can produce(a token or a number), so a failure
// here means the interpreter broke that promise.
static bool Append(void* obj_ptr, const char* fmt, va_list args) {
  char buf[256];
  int len = vsnprintf(buf, sizeof(buf), fmt, args);
  if(len < 0 || len >= (int)sizeof(buf)) return false;
  static_cast<std::string*>(obj_ptr)->append(buf, len);
  return true;
}

// Registers the pendant's host functions(GCodeGeneratorScr::HOST_FUNCTIONS).
// run.py defines it only for the current interpreter: the baseline has its
// position getters built in and never calls it.
void RegisterHostFunctions(LittleC& interpreter);

// Error text the way the pendant shows it
template<class T> std::string ErrorText(T& interpreter) {
  std::string out = interpreter.GetErrorText() ? interpreter.GetErrorText() : "Unknown error";
  if(interpreter.GetErrorLinePtr()) out += " in line " + std::to_string(interpreter.GetErrorLine()) + "\n" + std::string(interpreter.GetErrorLinePtr(), interpreter.GetErrorLineLen());
  return out;
}

// run.py builds this file against the interpreter of BASELINE_REF too, which
// may have an older API. The overloads are ranked by the last argument(0 is
// an int): the compiled interpreter with host functions is taken when LittleC
// has SetHostFunctions(), the output callback when it has SetOutput(), the
// output buffer otherwise.
template<class T> auto Run(T& interpreter, std::string& out, int) -> decltype(interpreter.SetHostFunctions(nullptr, 0, nullptr), bool()) {
  RegisterHostFunctions(interpreter);
  interpreter.SetOutput(Append, &out);
  int size = interpreter.CalculateRequiredSize();
  bool result = (size != 0);
  std::vector<uint32_t> buf;
  if(result) {
    buf.resize((size + 3) / 4);
    result = interpreter.Compile(buf.data(), size);
  }
  if(result) result = interpreter.Execute();
  if(!result) out = ErrorText(interpreter);
  return result;
}
template<class T> auto Run(T& interpreter, std::string& out, long) -> decltype(interpreter.SetOutput(nullptr, nullptr), bool()) {
  interpreter.SetOutput(Append, &out);
  bool result = interpreter.Prescan() && interpreter.Execute();
  if(!result) out = ErrorText(interpreter);
  return result;
}
template<class T> bool Run(T& interpreter, std::string& out, ...) {
  std::vector<char> output(1024 * 1024);
  interpreter.SetOutputBuf(output.data(), output.size());
  bool result = interpreter.Prescan();
  if(result) {
    interpreter.SetOutputBuf(output.data(), output.size());
    result = interpreter.Execute();
  }
  out = output.data();
  return result;
}

int main(int argc, char** argv) {
  if(argc != 2) return 2;
  std::ifstream input(argv[1]);
  if(!input) return 2;
  std::vector<char> source((std::istreambuf_iterator<char>(input)), {});
  source.push_back('\0');
  auto& comm = GrblComm::GetInstance();
  comm.number_of_axis = 3;
  comm.grbl_position[0] = Decimal32(10);
  comm.grbl_position[1] = Decimal32(20);
  comm.grbl_position[2] = Decimal32(30);
  LittleC interpreter;
  interpreter.SetPgmBuffer(source.data(), source.size());
  std::string output;
  if(!Run(interpreter, output, 0)) { std::cerr << output; return 1; }
  std::cout << output;
}
