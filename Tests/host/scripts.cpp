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

// run.py builds this file against the interpreter of BASELINE_REF too, which
// may still have the output buffer instead of the callback: the overload for
// the callback is taken when LittleC has SetOutput(), the other one otherwise.
template<class T> auto Run(T& interpreter, std::string& out, int) -> decltype(interpreter.SetOutput(nullptr, nullptr), bool()) {
  interpreter.SetOutput(Append, &out);
  bool result = interpreter.Prescan() && interpreter.Execute();
  if(!result) {
    out = interpreter.GetErrorText() ? interpreter.GetErrorText() : "Unknown error";
    if(interpreter.GetErrorLinePtr()) out += " in line " + std::to_string(interpreter.GetErrorLine()) + "\n" + std::string(interpreter.GetErrorLinePtr(), interpreter.GetErrorLineLen());
  }
  return result;
}
template<class T> bool Run(T& interpreter, std::string& out, long) {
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
