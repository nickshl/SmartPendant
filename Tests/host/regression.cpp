#include <cassert>
#include <vector>
#include <cstring>
#include <unistd.h>
#include <csignal>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <random>
#include <string>
#include "GrblComm.h"
#include "FramedUart.h"
#include "Little-C.h"
#include "sender.h"
#include "Version.h"

struct FakeUart : IUart {
  std::deque<uint8_t> incoming;
  std::vector<std::vector<uint8_t>> outgoing;
  Result write_result = Result::RESULT_OK;
  Result Init() override { return Result::RESULT_OK; }
  Result SetBaudRate(uint32_t) override { return Result::RESULT_OK; }
  Result Read(uint8_t& byte) override {
    if(incoming.empty()) return Result::ERR_UART_EMPTY;
    byte = incoming.front(); incoming.pop_front(); return Result::RESULT_OK;
  }
  Result Write(uint8_t* data, uint32_t size) override {
    if(write_result.IsGood()) outgoing.emplace_back(data, data + size);
    return write_result;
  }
  void frame(uint8_t seq, mpg_frame_type_t type, const std::vector<uint8_t>& payload) {
    uint8_t bytes[MPG_TRANSPORT_MAX_FRAME];
    size_t size = mpg_frame_build(bytes, seq, type, payload.data(), payload.size());
    incoming.insert(incoming.end(), bytes, bytes + size);
  }
  void line(const std::string& text) { incoming.insert(incoming.end(), text.begin(), text.end()); }
};

void setup(GrblComm& comm, IUart& uart) {
  comm.uart = &uart;
  comm.grbl_state = GrblComm::IDLE;
  comm.grbl_status = GrblComm::Status_OK;
  comm.grbl_mpgMode = true;
  comm.request_settings = false;
}
void dispatch(GrblComm& comm) {
  assert(!comm.messages.empty());
  memcpy(&comm.rcv_msg, comm.messages.front().data(), sizeof(comm.rcv_msg));
  comm.messages.pop_front();
  assert(comm.ProcessMessage().IsGood());
}

void comm_tests() {
  FakeUart wire;
  FramedUart framed(wire);
  framed.Init();
  GrblComm comm;
  setup(comm, framed);
  RtosTick::now = 0;
  uint32_t first = 0, second = 0;
  assert(comm.SendCmd("G0 X1\r", first).IsGood()); dispatch(comm);
  // Controller executed the line, but its transport ACK is delayed/lost.
  wire.frame(0, MpgFrame_Dat, {'o', 'k', '\n'}); comm.PollSerial();
  assert(comm.GetCmdResult(first) == GrblComm::Status_OK);
  assert(comm.SendCmd("G0 X2\r", second).IsGood()); dispatch(comm);
  assert(!comm.respond_pending && comm.send_id == first);
  assert(comm.GetCmdResult(second) == GrblComm::Status_Cmd_Not_Executed_Yet);
  // Priority stop/hold still gets through while the command retries.
  assert(comm.SendRealTimeCmd('!').IsGood()); dispatch(comm);
  wire.frame(0, MpgFrame_Ack, {MpgFrame_Dat}); comm.PollSerial();
  dispatch(comm);
  assert(comm.respond_pending && comm.send_id == second);
  wire.frame(1, MpgFrame_Dat, {'o', 'k', '\n'}); comm.PollSerial();
  assert(comm.GetCmdResult(second) == GrblComm::Status_OK);
  int commands = 0;
  for(auto& bytes : wire.outgoing) if(bytes[2] == MpgFrame_Dat) commands++;
  assert(commands == 2);

  FakeUart raw;
  GrblComm plain;
  setup(plain, raw);
  uint32_t id = 0;
  assert(plain.SendCmd("G0 X3\r", id).IsGood()); dispatch(plain);
  RtosTick::now = 301;
  plain.TimerExpired(0);
  assert(plain.send_id == id && !plain.respond_pending);
  assert(plain.GetCmdResult(id) == GrblComm::Status_Comm_Error);
  raw.line("ok\n"); plain.PollSerial();
  assert(plain.GetCmdResult(id) == GrblComm::Status_Comm_Error);
  assert(!plain.IsStatusReceivedAfterCmd(id));
  plain.send_id++;
  assert(!plain.IsStatusReceivedAfterCmd(id));

  GrblComm failed;
  setup(failed, raw);
  raw.write_result = Result::ERR_UART_TRANSMIT;
  assert(failed.SendCmd("G0 X4\r", id).IsGood()); dispatch(failed);
  assert(!failed.respond_pending && failed.GetCmdResult(id) == GrblComm::Status_Comm_Error);
  std::cout << "Communication fault tests passed\n";
}

// Is the last status newer than a command: it has to be requested after it
void status_after_cmd_tests() {
  FakeUart raw;
  GrblComm comm;
  setup(comm, raw);
  RtosTick::now = 1000;
  auto send = [&](const char* cmd) { uint32_t id = 0; RtosTick::now++; assert(comm.SendCmd(cmd, id).IsGood()); dispatch(comm); return id; };
  auto respond = [&](const char* text) { RtosTick::now++; raw.line(text); comm.PollSerial(); };
  auto request = [&]() { RtosTick::now++; comm.status_tx_timestamp = RtosTick::now; };
  auto answer = [&]() { RtosTick::now++; raw.line("<Idle|WPos:0,0,0>\n"); comm.PollSerial(); };

  // The last command sent
  request();
  uint32_t a = send("G0 X1\r");
  assert(!comm.IsStatusReceivedAfterCmd(a));           // Not acknowledged
  respond("ok\n");
  answer();                                            // Received after the command, but requested before it
  assert(comm.GetCmdResult(a) == GrblComm::Status_OK && !comm.IsStatusReceivedAfterCmd(a));
  request();
  assert(!comm.IsStatusReceivedAfterCmd(a));           // No answer yet
  answer();
  assert(comm.IsStatusReceivedAfterCmd(a));
  request();                                           // The next request changes nothing
  assert(comm.IsStatusReceivedAfterCmd(a));
  answer();
  assert(comm.IsStatusReceivedAfterCmd(a));

  // A command followed by the next one: status has to be requested after the next one was sent
  request();
  uint32_t b = send("G0 X2\r");
  assert(comm.GetCmdResult(a) == GrblComm::Status_Next_Cmd_Executed && !comm.IsStatusReceivedAfterCmd(a));
  answer();
  assert(!comm.IsStatusReceivedAfterCmd(a));
  request(); answer();
  assert(comm.IsStatusReceivedAfterCmd(a) && !comm.IsStatusReceivedAfterCmd(b));
  respond("ok\n");
  request();
  assert(comm.IsStatusReceivedAfterCmd(a) && !comm.IsStatusReceivedAfterCmd(b));
  answer();
  assert(comm.IsStatusReceivedAfterCmd(a) && comm.IsStatusReceivedAfterCmd(b));

  // A command that wasn't sent closes the question for everything before it
  uint32_t c = send("G0 X3\r");
  respond("error:20\n");
  uint32_t d = send("G0 X4\r");                        // Dropped: the previous one has failed
  request(); answer();
  assert(comm.GetCmdResult(b) == GrblComm::Status_Next_Cmd_Executed);
  for(uint32_t id : {a, b, c, d}) assert(!comm.IsStatusReceivedAfterCmd(id));

  // So does Stop
  comm.Stop(); dispatch(comm);
  uint32_t e = send("G0 X5\r");
  respond("ok\n");
  uint32_t f = send("G0 X6\r");
  request(); answer();
  assert(comm.IsStatusReceivedAfterCmd(e));
  comm.Stop(); dispatch(comm);
  request(); answer();
  for(uint32_t id : {a, b, c, d, e, f}) assert(!comm.IsStatusReceivedAfterCmd(id));

  // And the link that was lost and is back
  uint32_t g = send("G0 X7\r");
  RtosTick::now += 301;
  comm.TimerExpired(0);
  assert(comm.GetCmdResult(g) == GrblComm::Status_Comm_Error);
  request(); answer();
  assert(comm.GetCmdResult(g) == GrblComm::Status_Next_Cmd_Executed && comm.abort_id > g && !comm.IsStatusReceivedAfterCmd(g));

  // And control that is given away
  uint32_t next = comm.next_id;
  comm.mpg_mode_request = false;
  comm.ReleaseControl();
  assert(comm.abort_id == next && comm.send_id == next);
  std::cout << "Status after command tests passed\n";
}

void probe_tests() {
  GrblComm comm;
  FakeUart raw;
  setup(comm, raw);
  comm.number_of_axis = 3;
  auto parse = [&](const std::string& report) { raw.line(report + "\n"); comm.PollSerial(); };
  parse("[PRB:1,2,3:1]");
  assert(comm.IsProbeDataReceived() && comm.IsProbeSucceed());
  parse("[PRB:1,2,3:1]"); // Same position is still a fresh report.
  assert(comm.IsProbeDataReceived() && comm.IsProbeSucceed());
  for(const auto& bad : {"[PRB:12.3:1]", "[PRB:1,2:1]", "[PRB:1,2,3,4:1]",
      "[PRB:1,garbage,3:1]", "[PRB:1,nan,3:1]", "[PRB:1,inf,3:1]",
      "[PRB:1,1e99,3:1]", "[PRB:1,2,3]", "[PRB:1,2,3:10]", "[PRB:1,2,3:1",
      "[PRB:1,2,3:1]junk", "[PRB:]", "[PRB:1,2,3:]", "[PRB:1,2,3:1x]"}) {
    parse(bad);
    assert(!comm.IsProbeDataReceived() && !comm.IsProbeSucceed());
    assert(comm.grbl_probe_position[0] == Decimal32(1) && comm.grbl_probe_position[1] == Decimal32(2) && comm.grbl_probe_position[2] == Decimal32(3));
  }
  parse("[PRB:-1.25,0,3.5:0]");
  assert(comm.IsProbeDataReceived() && !comm.IsProbeSucceed());
  assert(comm.grbl_probe_position[0] == Decimal32(-125, 100));
  // Exercise complete malformed buffers, not only zero-padded UART storage.
  std::mt19937 rng(std::random_device{}());
  for(int test = 0; test < 10000; test++) {
    std::string text;
    for(unsigned n = rng() % 60; n; n--) text += "0123456789.,:]-+nifaex"[rng() % 20];
    std::vector<char> data(text.begin(), text.end()); data.push_back(0);
    comm.ParseProbeReport(data.data());
  }
  std::cout << "Probe validation and randomized bounds tests passed\n";
}

// Tool table from "$#", current tool from status report, tool table commands
// Status report fields are split by NextField(), not strtok(): newlib
// allocates the strtok() state on the first call.
void status_fields_tests() {
  // NextField() terminates the field and returns the next one
  char str[] = "Idle||Ln:7>";
  char* next = GrblComm::NextField(str);
  assert(std::string(str) == "Idle" && next == str + 5);
  char* last = GrblComm::NextField(next);
  assert(std::string(next) == "" && std::string(last) == "Ln:7>");
  assert(GrblComm::NextField(last) == nullptr && std::string(last) == "Ln:7>");
  GrblComm comm;
  FakeUart raw;
  setup(comm, raw);
  comm.number_of_axis = 3;
  auto parse = [&](const std::string& report) { raw.line(report + "\n"); comm.PollSerial(); };
  parse("<Run|MPos:0.000,0.000,0.000|Ln:12|FS:0,0|T:4>");
  assert(comm.GetState() == GrblComm::RUN && comm.GetLineNumber() == 12u && comm.GetCurrentTool() == 4u);
  // Empty fields match nothing, the fields after them are still parsed
  parse("<Hold:0||Ln:7||T:2>");
  assert(comm.GetState() == GrblComm::HOLD && comm.GetLineNumber() == 7u && comm.GetCurrentTool() == 2u);
  // Reports without other fields don't break parsing(grblHAL always sends
  // a position after the state)
  parse("<Idle>");
  parse("<>");
  parse("<|>");
  std::cout << "Status field tests passed\n";
}

// Commands from a host program on a PC: "[SMARTPENDANT:...]", USB only
void host_command_tests() {
  GrblComm comm;
  FakeUart raw;
  setup(comm, raw);
  auto parse = [&](const std::string& report) { raw.line(report + "\n"); comm.PollSerial(); };
  // Answer goes out as is, in queue order, nothing waits for "ok"
  auto answer = [&]() {
    assert(comm.messages.size() == 1u);
    dispatch(comm);
    return std::string(raw.outgoing.back().begin(), raw.outgoing.back().end());
  };
  char version[64];
  snprintf(version, sizeof(version), ";$SMARTPENDANT:VERSION=%d.%03d.%d\r", VERSION_MAJOR, VERSION_MINOR, VERSION_BUILD);
  // Command text inside a controller message isn't a command
  parse("[MSG:[SMARTPENDANT:BOOTLOADER]]");
  parse("[MSG:[SMARTPENDANT:VERSION]]");
  assert(comm.messages.empty() && Bootloader::reboots == 0u && raw.outgoing.empty());
  parse("[SMARTPENDANT:VERSION]");
  assert(answer() == version);
  assert(!comm.respond_pending);
  // Unknown and malformed commands are ignored
  parse("[SMARTPENDANT:FOO]");
  parse("[SMARTPENDANT:VERSION");
  parse("[SMARTPENDANT:]");
  assert(comm.messages.empty());
  // Bootloader: refused while the controller isn't idle
  for(GrblComm::state_t st : {GrblComm::RUN, GrblComm::HOLD, GrblComm::JOG, GrblComm::TOOL, GrblComm::ALARM}) {
    comm.grbl_state = st;
    parse("[SMARTPENDANT:BOOTLOADER]");
    assert(answer() == ";$SMARTPENDANT:BOOTLOADER=BUSY\r" && Bootloader::reboots == 0u);
  }
  // Idle or no controller: the answer is written directly, then the reboot
  uint32_t reboots = 0u;
  for(GrblComm::state_t st : {GrblComm::IDLE, GrblComm::UNKNOWN}) {
    comm.grbl_state = st;
    size_t count = raw.outgoing.size();
    parse("[SMARTPENDANT:BOOTLOADER]");
    assert(comm.messages.empty() && raw.outgoing.size() == count + 1u);
    assert(std::string(raw.outgoing.back().begin(), raw.outgoing.back().end()) == ";$SMARTPENDANT:BOOTLOADER=OK\r");
    assert(Bootloader::reboots == ++reboots);
  }
  std::cout << "Host command tests passed\n";
}

void tool_table_tests() {
  GrblComm comm;
  FakeUart raw;
  setup(comm, raw);
  comm.number_of_axis = 3;
  auto parse = [&](const std::string& report) { raw.line(report + "\n"); comm.PollSerial(); };
  auto sent = [&]() {
    assert(!comm.messages.empty());
    std::string cmd((const char*)comm.messages.back().data() + sizeof(uint32_t));
    comm.messages.clear();
    return cmd.substr(0, cmd.find('\0'));
  };

  // Format before build 20251111: number, offsets, radius. Tool number is
  // the index, number of tools is the highest number.
  parse("[G54:0.000,0.000,0.000]");
  parse("[T:1|0.000,0.000,-12.345|0.000]");
  parse("[T:2|0.000,0.000,0.000|0.000]");
  parse("[T:3|0.000,0.000,3.000|0.000]");
  // Number of tools is published when the report ends: "[TLO:...]" follows
  // the tool table in "$#"
  assert(comm.GetToolTableCount() == 0);
  parse("[TLO:0.000]");
  assert(comm.GetToolTableCount() == 3);
  // Reported alone it doesn't change the number of tools
  parse("[TLO:1.000]");
  assert(comm.GetToolTableCount() == 3);
  assert(comm.IsToolUsable(1) && comm.GetToolOffset(1) == -12345);
  // Zero Z: usable, zero is a valid offset
  assert(comm.IsToolUsable(2) && comm.GetToolOffset(2) == 0);
  assert(comm.IsToolUsable(3) && comm.GetToolOffset(3) == 3000);
  // Out of range tools
  assert(!comm.IsToolInTable(0) && !comm.IsToolInTable(4) && !comm.IsToolInTable(33) && comm.GetToolOffset(4) == 0);
  assert(!comm.IsToolUsable(0) && !comm.IsToolUsable(4) && !comm.IsToolUsable(33));

  // Since 20251111 lathe data, name and pocket follow. A tool with an offset
  // on any other axis isn't usable: its offset can't be applied safely. The
  // radius doesn't make it unusable - G43 never uses it.
  comm.number_of_axis = 4;
  // While the table is reported again number of tools doesn't change: it
  // doesn't drop to zero and grow back
  parse("[G54:0.000,0.000,0.000,0.000]");
  assert(comm.GetToolTableCount() == 3 && comm.IsToolInTable(1));
  parse("[T:1|0.000,0.000,-5.500,0.000|0.000|6,0,0|End mill 6mm|1]");
  assert(comm.GetToolTableCount() == 3);
  parse("[T:2|1.000,0.000,1.000,0.000|0.000|6,0,0|]");
  parse("[T:3|0.000,-1.000,1.000,0.000|0.000|6,0,0|]");
  parse("[T:4|0.000,0.000,1.000,0.000|0.500|6,0,0|]");
  parse("[T:5|0.000,0.000,1.000,15.000|0.000|6,0,0|]");
  parse("[T:6|0.000,0.000,1.000,0.000|0.000|6,0,0|]");
  assert(comm.GetToolTableCount() == 3);
  parse("[TLO:0.000]");
  assert(comm.GetToolTableCount() == 6);
  assert(comm.IsToolUsable(1) && comm.GetToolOffset(1) == -5500);
  // Not usable tools keep their Z for display
  for(uint32_t tool : {2u, 3u, 5u}) assert(comm.IsToolInTable(tool) && !comm.IsToolUsable(tool) && comm.GetToolOffset(tool) == 1000);
  // Radius is kept and shown as diameter, the tool with it is usable
  assert(comm.IsToolUsable(4) && comm.GetToolOffset(4) == 1000 && comm.GetToolRadius(4) == Decimal32(500, 1000));
  for(uint32_t tool : {1u, 2u, 3u, 5u, 6u}) assert(comm.GetToolRadius(tool) == Decimal32());
  assert(comm.IsToolUsable(6) && comm.GetToolOffset(6) == 1000);
  // Same tool again replaces its data, usable both ways
  parse("[T:2|0.000,0.000,2.000,0.000|0.000|6,0,0|]");
  assert(comm.IsToolUsable(2) && comm.GetToolOffset(2) == 2000);
  parse("[T:1|0.000,0.000,-5.500,0.000|0.100|6,0,0|]");
  assert(comm.IsToolUsable(1) && comm.GetToolOffset(1) == -5500 && comm.GetToolRadius(1) == Decimal32(100, 1000));
  // Radius is kept as reported, with its decimals
  parse("[T:1|0.000,0.000,-5.500,0.000|1.5875|6,0,0|]");
  assert(comm.GetToolRadius(1) == Decimal32(15875, 10000));
  // Radius back to zero is replaced too
  parse("[T:1|0.000,0.000,-5.500,0.000|0.000|6,0,0|]");
  assert(comm.GetToolRadius(1) == Decimal32());
  // No radius for tools out of the table
  assert(comm.GetToolRadius(0) == Decimal32() && comm.GetToolRadius(7) == Decimal32() && comm.GetToolRadius(33) == Decimal32());

  // Malformed entries and tools above the table size are ignored
  for(const auto& bad : {"[T:|0,0,1,0|0]", "[T:8|0,0,1,0]", "[T:]", "[T:x|0,0,1,0|0]", "[T:9]", "[T:-1|0,0,1,0|0]",
      "[T:0|0,0,1,0|0]", "[T:33|0,0,1,0|0]", "[T:101|0,0,1,0|0]"}) {
    parse(bad);
    assert(comm.GetToolTableCount() == 6);
  }

  // Imperial: values are in report units
  comm.measurement_system = GrblComm::MEASUREMENT_SYSTEM_IMPERIAL;
  parse("[G54:0.0000,0.0000,0.0000,0.0000]");
  parse("[T:1|0.0000,0.0000,-0.5000,0.000|0.1250]");
  parse("[TLO:0.0000]");
  // Tools removed from the table don't stay
  assert(comm.GetToolTableCount() == 1);
  assert(comm.GetToolOffset(1) == -5000 && comm.GetToolRadius(1) == Decimal32(1250, 10000));

  // Current tool: status report, full report on settings request
  parse("<Idle|MPos:0.000,0.000,0.000,0.000|FS:0,0|T:5>");
  assert(comm.GetCurrentTool() == 5);
  parse("<Idle|MPos:0.000,0.000,0.000,0.000|FS:0,0>"); // Reported only on change
  assert(comm.GetCurrentTool() == 5);
  comm.request_settings = true;
  comm.status_received = true;
  raw.outgoing.clear();
  RtosTick::now += 1000;
  comm.TimerExpired(0);
  assert(raw.outgoing.size() == 1 && raw.outgoing[0] == std::vector<uint8_t>{GrblComm::CMD_STATUS_REPORT_ALL});
  parse("<Idle|MPos:0.000,0.000,0.000,0.000|FS:0,0|T:6>");
  assert(comm.GetCurrentTool() == 6 && comm.GetState() == GrblComm::IDLE);
  comm.messages.clear();

  // Commands: value in report units with units in the same block
  parse("[G54:0.000,0.000,0.000,0.000]");
  parse("[T:1|0.000,0.000,-0.5000,0.000|0.000]");
  parse("[T:2|0.000,0.000,0.000,0.000|0.000]");
  parse("[T:3|1.000,0.000,0.000,0.000|3.000]");
  parse("[TLO:0.000]");
  uint32_t id = 0;
  // All other offsets are zeroed, also for a tool that has them: it is
  // usable after that. The radius isn't sent - the controller keeps it.
  assert(comm.SetToolTableOffset(1, -5000, id).IsGood() && sent() == "G20G10L1P1X0Y0Z-0.5000A0\r");
  comm.measurement_system = GrblComm::MEASUREMENT_SYSTEM_METRIC;
  assert(!comm.IsToolUsable(3));
  assert(comm.SetToolTableOffset(3, -12345, id).IsGood() && sent() == "G21G10L1P3X0Y0Z-12.345A0\r");
  assert(comm.IsToolUsable(3) && comm.GetToolRadius(3) == Decimal32(3000, 1000));
  comm.number_of_axis = 3;
  assert(comm.SetToolTableOffset(2, 1000, id).IsGood() && sent() == "G21G10L1P2X0Y0Z1.000\r");
  // Copy is updated at once, so the offset can be applied right after it
  assert(comm.IsToolUsable(2) && comm.GetToolOffset(2) == 1000);
  comm.number_of_axis = 6;
  assert(comm.SetToolTableOffset(2, 1000, id).IsGood() && sent() == "G21G10L1P2X0Y0Z1.000A0B0C0\r");
  // Radius: only R, with its own decimals, units in the same block. The
  // copy is updated at once, offsets aren't touched.
  assert(comm.SetToolTableRadius(2, Decimal32(3175, 1000), id).IsGood() && sent() == "G21G10L1P2R3.175\r");
  assert(comm.GetToolRadius(2) == Decimal32(3175, 1000) && comm.GetToolOffset(2) == 1000 && comm.IsToolUsable(2));
  assert(comm.SetToolTableRadius(2, Decimal32(15875, 10000), id).IsGood() && sent() == "G21G10L1P2R1.5875\r");
  assert(comm.GetToolRadius(2) == Decimal32(15875, 10000));
  assert(comm.SetToolTableRadius(2, Decimal32(0, 1000), id).IsGood() && sent() == "G21G10L1P2R0.000\r");
  assert(comm.GetToolRadius(2) == Decimal32());
  comm.measurement_system = GrblComm::MEASUREMENT_SYSTEM_IMPERIAL;
  assert(comm.SetToolTableRadius(3, Decimal32(1250, 10000), id).IsGood() && sent() == "G20G10L1P3R0.1250\r");
  assert(comm.SetToolTableRadius(3, Decimal32(6255, 100000), id).IsGood() && sent() == "G20G10L1P3R0.06255\r");
  assert(comm.GetToolRadius(3) == Decimal32(6255, 100000));
  comm.measurement_system = GrblComm::MEASUREMENT_SYSTEM_METRIC;
  // Negative radius isn't a cutter
  assert(comm.SetToolTableRadius(2, Decimal32(-1, 1000), id) == Result::ERR_BAD_PARAMETER && comm.messages.empty());
  // Without ATC tool is declared current, its offset is applied - also zero
  // one. Tool with X set isn't usable: it is refused, nothing is sent.
  assert(comm.SetToolTableOffset(2, 0, id).IsGood());
  parse("[T:3|1.000,0.000,1.000,0.000,0.000,0.000|0.000]");
  assert(!comm.IsToolUsable(3) && comm.GetToolOffset(3) == 1000);
  comm.messages.clear();
  parse("[NEWOPT:ENUMS,RT+,HOME,TC,SED]");
  assert(!comm.IsAtcPresent() && !comm.IsAtcOnline());
  assert(comm.ChangeTool(1, id).IsGood() && sent() == "M61Q1G43H1\r");
  assert(comm.ChangeTool(2, id).IsGood() && sent() == "M61Q2G43H2\r");
  assert(comm.ChangeTool(3, id) == Result::ERR_BAD_PARAMETER && comm.messages.empty());
  // With ATC tool is changed, refused while ATC is offline
  parse("[NEWOPT:ENUMS,RT+,HOME,ATC=1,SED]");
  assert(comm.IsAtcPresent() && comm.IsAtcOnline());
  assert(comm.ChangeTool(1, id).IsGood() && sent() == "T1M6G43H1\r");
  assert(comm.ChangeTool(2, id).IsGood() && sent() == "T2M6G43H2\r");
  assert(comm.ChangeTool(3, id) == Result::ERR_BAD_PARAMETER && comm.messages.empty());
  // Current tool isn't changed, its offset is applied again - also when ATC
  // is offline
  parse("<Idle|MPos:0.000,0.000,0.000,0.000|FS:0,0|T:1>");
  assert(comm.ChangeTool(1, id).IsGood() && sent() == "M61Q1G43H1\r");
  parse("[NEWOPT:ENUMS,RT+,HOME,ATC=0,SED]");
  assert(comm.IsAtcPresent() && !comm.IsAtcOnline());
  assert(comm.ChangeTool(1, id).IsGood() && sent() == "M61Q1G43H1\r");
  assert(comm.ChangeTool(2, id) == Result::ERR_CANNOT_EXECUTE && comm.messages.empty());
  // Deselect: tool 0 is no tool, offset is disabled. ATC unloads the tool,
  // refused while ATC is offline.
  assert(comm.DeselectTool(id) == Result::ERR_CANNOT_EXECUTE && comm.messages.empty());
  parse("[NEWOPT:ENUMS,RT+,HOME,ATC=1,SED]");
  assert(comm.DeselectTool(id).IsGood() && sent() == "T0M6G49\r");
  parse("<Idle|MPos:0.000,0.000,0.000,0.000|FS:0,0|T:0>");
  assert(comm.DeselectTool(id).IsGood() && sent() == "M61Q0G49\r");
  parse("[NEWOPT:ENUMS,RT+,HOME,ATC=0,SED]");
  assert(comm.DeselectTool(id).IsGood() && sent() == "M61Q0G49\r");
  parse("[NEWOPT:ENUMS,RT+,HOME,SED]");
  assert(!comm.IsAtcPresent());
  parse("<Idle|MPos:0.000,0.000,0.000,0.000|FS:0,0|T:1>");
  assert(comm.DeselectTool(id).IsGood() && sent() == "M61Q0G49\r");
  // Tools that aren't in the table
  assert(comm.SetToolTableRadius(0, Decimal32(), id) == Result::ERR_BAD_PARAMETER && comm.messages.empty());
  for(uint32_t tool : {4u, 33u}) {
    assert(comm.SetToolTableOffset(tool, 0, id) == Result::ERR_BAD_PARAMETER);
    assert(comm.SetToolTableRadius(tool, Decimal32(), id) == Result::ERR_BAD_PARAMETER && comm.messages.empty());
    assert(comm.ChangeTool(tool, id) == Result::ERR_BAD_PARAMETER && comm.messages.empty());
  }
  // Only in Idle
  comm.grbl_state = GrblComm::RUN;
  assert(comm.SetToolTableOffset(1, 0, id) == Result::ERR_CANNOT_EXECUTE);
  assert(comm.SetToolTableRadius(1, Decimal32(), id) == Result::ERR_CANNOT_EXECUTE && comm.messages.empty());
  assert(comm.ChangeTool(1, id) == Result::ERR_CANNOT_EXECUTE && comm.messages.empty());
  assert(comm.DeselectTool(id) == Result::ERR_CANNOT_EXECUTE && comm.messages.empty());

  // Random garbage must not fault
  std::mt19937 rng(std::random_device{}());
  for(int test = 0; test < 10000; test++) {
    std::string text;
    for(unsigned n = rng() % 60; n; n--) text += "0123456789.,|:]-+ abx"[rng() % 21];
    std::vector<char> data(text.begin(), text.end()); data.push_back(0);
    comm.ParseToolData(data.data());
    assert(comm.GetToolTableCount() <= NumberOf(comm.tool_table_z));
  }
  std::cout << "Tool table tests passed\n";
}

// Probe sequences keep machine positions: moves go to them with G53, probes
// as a distance(G91)
void machine_move_tests() {
  GrblComm comm;
  FakeUart raw;
  setup(comm, raw);
  comm.number_of_axis = 4;
  comm.rotary_axis_mask = 1u; // A is rotary
  comm.measurement_system = GrblComm::MEASUREMENT_SYSTEM_METRIC;
  auto parse = [&](const std::string& report) { raw.line(report + "\n"); comm.PollSerial(); };
  auto sent = [&]() {
    assert(!comm.messages.empty());
    std::string cmd((const char*)comm.messages.back().data() + sizeof(uint32_t));
    comm.messages.clear();
    return cmd.substr(0, cmd.find('\0'));
  };

  // Probing: a work position(G90) or a distance(G91). G38.x can't be used
  // with G53, probe sequences send a distance to a machine position.
  uint32_t id = 0u;
  parse("<Idle|MPos:10.000,20.000,-5.000,90.000|FS:0,0|WCO:1.500,-2.000,-30.250,45.000>");
  assert(comm.GetState() == GrblComm::IDLE);
  assert(comm.ProbeAxisTowardWorkpiece(GrblComm::AXIS_X, 5000, 10000u, id).IsGood() && sent() == "G90G21G94G38.2X5.000F100.00\r" && id != 0u);
  assert(comm.ProbeAxisTowardWorkpiece(GrblComm::AXIS_X, -5000, 10000u, id, false).IsGood() && sent() == "G90G21G94G38.3X-5.000F100.00\r");
  assert(comm.ProbeAxisAwayFromWorkpiece(GrblComm::AXIS_Z, 1000, 10000u, id).IsGood() && sent() == "G90G21G94G38.4Z1.000F100.00\r");
  assert(comm.ProbeAxisTowardWorkpiece(GrblComm::AXIS_X, 2345, 10000u, id, true, false).IsGood() && sent() == "G91G21G94G38.2X2.345F100.00\r");
  assert(comm.ProbeAxisTowardWorkpiece(GrblComm::AXIS_Z, -1000, 10000u, id, false, false).IsGood() && sent() == "G91G21G94G38.3Z-1.000F100.00\r");
  assert(comm.ProbeAxisAwayFromWorkpiece(GrblComm::AXIS_X, -3000, 10000u, id, false).IsGood() && sent() == "G91G21G94G38.4X-3.000F100.00\r");
  // Probe report flags are cleared for the new command
  comm.grbl_probe_data_received = true;
  comm.grbl_probe_success = true;
  assert(comm.ProbeAxisAwayFromWorkpiece(GrblComm::AXIS_Y, 1000, 5000u, id, false).IsGood() && sent() == "G91G21G94G38.4Y1.000F50.00\r");
  assert(!comm.IsProbeDataReceived() && !comm.IsProbeSucceed());
  // Imperial
  comm.measurement_system = GrblComm::MEASUREMENT_SYSTEM_IMPERIAL;
  assert(comm.ProbeAxisTowardWorkpiece(GrblComm::AXIS_Y, -1000, 1000u, id, true, false).IsGood() && sent() == "G91G20G94G38.2Y-0.1000F10.00\r");
  comm.measurement_system = GrblComm::MEASUREMENT_SYSTEM_METRIC;

  // Moves: G90 on the line(LinuxCNC refuses G53 in G91), units, G53 with G0
  // or G1 on the same line, G94 with feed
  assert(comm.MoveAxisInMachineCoodinates(GrblComm::AXIS_X, 12345, 0u, id).IsGood() && sent() == "G90G21G53G0X12.345\r" && id != 0u);
  assert(comm.MoveAxisInMachineCoodinates(GrblComm::AXIS_Z, -1000, 50000u, id).IsGood() && sent() == "G90G21G94G53G1Z-1.000F500.00\r");
  // Rotary axis: degrees in both measurement systems
  comm.measurement_system = GrblComm::MEASUREMENT_SYSTEM_IMPERIAL;
  assert(comm.MoveAxisInMachineCoodinates(GrblComm::AXIS_A, 270000, 1080000u, id).IsGood() && sent() == "G90G20G94G53G1A270.000F10800.00\r");
  assert(comm.MoveAxisInMachineCoodinates(GrblComm::AXIS_Y, -5000, 0u, id).IsGood() && sent() == "G90G20G53G0Y-0.5000\r");
  // Command ID is tracked like any other move
  uint32_t last = id;
  assert(comm.MoveAxisInMachineCoodinates(GrblComm::AXIS_Y, 0, 0u, id).IsGood() && id != last);
  comm.messages.clear();
  // Bad axis, not Idle
  assert(comm.MoveAxisInMachineCoodinates(GrblComm::AXIS_C, 0, 0u, id) == Result::ERR_BAD_PARAMETER && comm.messages.empty());
  assert(comm.ProbeAxisTowardWorkpiece(GrblComm::AXIS_C, 0, 100u, id, true, false) == Result::ERR_BAD_PARAMETER && comm.messages.empty());
  comm.grbl_state = GrblComm::RUN;
  assert(comm.MoveAxisInMachineCoodinates(GrblComm::AXIS_X, 0, 0u, id) == Result::ERR_CANNOT_EXECUTE && comm.messages.empty());
  assert(comm.ProbeAxisAwayFromWorkpiece(GrblComm::AXIS_X, 0, 100u, id, false) == Result::ERR_CANNOT_EXECUTE && comm.messages.empty());
  // Tool length offset: of all axes, or a single value for the tool length
  // axis(grblHAL with TOOL_LENGTH_OFFSET_AXIS, Grbl) - it is Z
  comm.measurement_system = GrblComm::MEASUREMENT_SYSTEM_METRIC;
  parse("[TLO:0.000,0.000,1.500,0.000]");
  assert(comm.GetToolLengthOffset() == 1500);
  parse("[TLO:-2.250]");
  assert(comm.GetToolLengthOffset() == -2250);
  // Only the value list counts: comma after it doesn't make it all axes
  parse("[TLO:-1.000]x,y");
  assert(comm.GetToolLengthOffset() == -1000);
  // Machine without Z axis: single value is the first axis
  comm.number_of_axis = 2;
  parse("[TLO:3.000]");
  assert(comm.grbl_tool_length_offset[GrblComm::AXIS_X] == Decimal32(3000, 1000) && comm.GetToolLengthOffset() == -1000);
  comm.number_of_axis = 4;
  std::cout << "Machine coordinate move tests passed\n";
}

// Realtime command characters in a command are replaced: controller would act
// on them even inside a comment
void realtime_filter_tests() {
  GrblComm comm;
  FakeUart raw;
  setup(comm, raw);
  comm.number_of_axis = 3;
  raw.line("<Idle|MPos:0.000,0.000,0.000|FS:0,0>\n");
  comm.PollSerial();
  assert(comm.GetState() == GrblComm::IDLE);
  auto send = [&](const std::string& cmd) {
    comm.messages.clear();
    uint32_t id = 0u;
    assert(comm.SendCmd(cmd.c_str(), id).IsGood() && id != 0u && comm.messages.size() == 1u);
    std::string sent((const char*)comm.messages.back().data() + sizeof(uint32_t));
    return sent.substr(0, sent.find('\0'));
  };
  // Legacy realtime commands: feed hold, cycle start, status report
  assert(send("N10G0X10(Check!)\r") == "N10G0X10(Check_)\r");
  assert(send("G0X1(~?)\r") == "G0X1(__)\r");
  // Outside comment it isn't g-code anyway: controller answers error
  assert(send("G0X10!\r") == "G0X10_\r");
  // Bytes 0x80 and above: each one is '_'. Text in UTF-8: 0x9F soft e-stop,
  // 0x81 cycle start, 0xA0 flood coolant toggle.
  assert(send("(\xD0\x9F\xD0\xBE 6\xD0\xBC)\r") == "(____ 6__)\r");
  assert(send("(\xD1\x81\xD0\xA0)\r") == "(____)\r");
  assert(send("(90\xB0 \xFF)\r") == "(90_ _)\r");
  assert(send("G0\x85\x85X1\r") == "G0__X1\r");
  // Control characters: reset, stop, exit, DEL. Tab is space.
  assert(send("G0\x18X1\x19\x03\x7F\r") == "G0_X1___\r");
  assert(send("G0\tX1\r") == "G0 X1\r");
  // Line ends stay, ordinary text stays
  assert(send("$J=G91X1F100\r\n") == "$J=G91X1F100\r\n");
  assert(send("(MSG, Tool 2: 6mm [flat] #5 = 1.5*2)\r") == "(MSG, Tool 2: 6mm [flat] #5 = 1.5*2)\r");
  // Longest command still fits, a longer one is refused
  std::string longest(127u, 'G');
  assert(send(longest) == longest);
  std::string high(127u, '\xD0');
  assert(send(high) == std::string(127u, '_'));
  uint32_t id = 0u;
  comm.messages.clear();
  assert(!comm.SendCmd(std::string(128u, 'G').c_str(), id).IsGood() && comm.messages.empty());
  std::cout << "Realtime filter tests passed\n";
}

// Alarm code: Alarm_None without alarm, the code from "ALARM:N" line or from
// the status report("Alarm:N"), Alarm_Unknown if alarm has no known code
void alarm_tests() {
  GrblComm comm;
  FakeUart raw;
  setup(comm, raw);
  comm.number_of_axis = 3;
  auto parse = [&](const std::string& line) { raw.line(line + "\n"); comm.PollSerial(); };
  const std::string pos = "|MPos:0.000,0.000,0.000|FS:0,0>";

  parse("<Idle" + pos);
  assert(comm.GetState() == GrblComm::IDLE && comm.GetAlarm() == GrblComm::Alarm_None);
  // Line comes first, report without code keeps it
  parse("ALARM:1");
  assert(comm.GetAlarm() == GrblComm::Alarm_HardLimit);
  parse("<Alarm" + pos);
  assert(comm.GetState() == GrblComm::ALARM && comm.GetAlarm() == GrblComm::Alarm_HardLimit);
  // Code in the report is the latest one: new alarm while in alarm
  parse("<Alarm:10" + pos);
  assert(comm.GetAlarm() == GrblComm::Alarm_EStop);
  parse("<Alarm" + pos);
  assert(comm.GetAlarm() == GrblComm::Alarm_EStop);
  // Leaving alarm clears it
  parse("<Idle" + pos);
  assert(comm.GetAlarm() == GrblComm::Alarm_None);
  // Alarm without code anywhere(line was missed, short reports only)
  parse("<Alarm" + pos);
  assert(comm.GetAlarm() == GrblComm::Alarm_Unknown);
  // Full report brings the code, later short reports keep it
  parse("<Alarm:5" + pos);
  assert(comm.GetAlarm() == GrblComm::Alarm_ProbeFailContact);
  parse("<Alarm" + pos);
  assert(comm.GetAlarm() == GrblComm::Alarm_ProbeFailContact);
  parse("<Idle" + pos);
  // New codes are known, codes beyond them aren't
  parse("ALARM:22");
  assert(comm.GetAlarm() == GrblComm::Alarm_BufferOverflow);
  parse("<Alarm:23" + pos);
  assert(comm.GetAlarm() == GrblComm::Alarm_Unknown);
  parse("<Idle" + pos);
  parse("ALARM:0");
  assert(comm.GetAlarm() == GrblComm::Alarm_Unknown);
  parse("<Alarm" + pos);
  assert(comm.GetAlarm() == GrblComm::Alarm_Unknown);
  std::cout << "Alarm tests passed\n";
}

// Error codes: controller codes are 8 bit, pendant's internal codes are from
// 0x100 and can't collide with them
void status_code_tests() {
  GrblComm comm;
  FakeUart raw;
  setup(comm, raw);
  auto parse = [&](const std::string& line) { raw.line(line + "\n"); comm.PollSerial(); };
  // Answer to the command in flight
  auto answer = [&](const std::string& line) { comm.send_id = 1u; comm.respond_pending = true; parse(line); };

  // grblHAL codes above 83 are errors of the command, not pendant's states
  answer("error:85");
  assert(comm.GetCmdResult(1u) == GrblComm::Status_FsFormatFailed);
  assert(comm.GetCmdResult(1u) != GrblComm::Status_Cmd_Not_Executed_Yet);
  answer("error:84");
  assert(comm.GetCmdResult(1u) == GrblComm::Status_FileOpenFailed);
  answer("error:93");
  assert(comm.GetCmdResult(1u) == GrblComm::Status_GCodeBadComment);
  answer("error:253");
  assert(comm.GetCmdResult(1u) == GrblComm::Status_UserException);
  // Corrupted code: never an internal code, never OK
  answer("error:300");
  assert(comm.GetCmdResult(1u) == GrblComm::Status_Unhandled);
  answer("error:256");
  assert(comm.GetCmdResult(1u) == GrblComm::Status_Unhandled);
  answer("error:0");
  assert(comm.GetCmdResult(1u) == GrblComm::Status_Unhandled);
  answer("error:x");
  assert(comm.GetCmdResult(1u) == GrblComm::Status_Unhandled);

  // Names
  assert(std::string(comm.GetStatusName(GrblComm::Status_OK)) == "OK");
  assert(std::string(comm.GetStatusName(GrblComm::Status_GCodeCoordSystemLocked)) == "GCode Coord System Locked");
  assert(std::string(comm.GetStatusName(GrblComm::Status_AuxiliaryPortUnavailable)) == "Auxiliary Port Unavailable");
  assert(std::string(comm.GetStatusName(GrblComm::Status_SDNotMounted)) == "SD Not Mounted");
  assert(std::string(comm.GetStatusName(GrblComm::Status_FsReadOnly)) == "Fs Read Only");
  assert(std::string(comm.GetStatusName(GrblComm::Status_BTInitError)) == "BT Init Error");
  assert(std::string(comm.GetStatusName(GrblComm::Status_FlowControlOutOfMemory)) == "Flow Control Out Of Memory");
  assert(std::string(comm.GetStatusName(GrblComm::Status_FsFormatFailed)) == "Fs Format Failed");
  assert(std::string(comm.GetStatusName(GrblComm::Status_GCodeBadComment)) == "GCode Bad Comment");
  assert(std::string(comm.GetStatusName(GrblComm::Status_UserException)) == "User Exception");
  assert(std::string(comm.GetStatusName(GrblComm::Status_Next_Cmd_Executed)) == "Next Cmd Executed");
  assert(std::string(comm.GetStatusName(GrblComm::Status_Cmd_Not_Executed_Yet)) == "Cmd Not Executed Yet");
  assert(std::string(comm.GetStatusName(GrblComm::Status_Comm_Error)) == "Comm Error");
  assert(std::string(comm.GetStatusName(GrblComm::Status_Unhandled)) == "Unhandled");
  // Codes grblHAL doesn't use
  assert(std::string(comm.GetStatusName((GrblComm::status_t)59)) == "Unknown");
  assert(std::string(comm.GetStatusName((GrblComm::status_t)68)) == "Unknown");
  assert(std::string(comm.GetStatusName((GrblComm::status_t)200)) == "Unknown");
  // Alarm names match the codes
  assert(std::string(GrblComm::grbl_alarm_str[GrblComm::Alarm_HomingFail]) == "Homing Fail");
  assert(std::string(GrblComm::grbl_alarm_str[GrblComm::Alarm_BufferOverflow]) == "Buffer Overflow");
  std::cout << "Status code tests passed\n";
}

void sender_tests() {
  for(auto status : {GrblComm::Status_OK, GrblComm::Status_Comm_Error,
                     GrblComm::Status_Next_Cmd_Executed, GrblComm::Status_Cmd_Not_Executed_Yet}) {
    FakeUart wire;
    GrblComm comm;
    setup(comm, wire);
    comm.send_id = 1;
    comm.next_id = 3;
    comm.grbl_status = status;
    if(status == GrblComm::Status_Next_Cmd_Executed) comm.send_id = 2;
    if(status == GrblComm::Status_Cmd_Not_Executed_Yet) comm.respond_pending = true;
    ProgramSender sender(comm);
    sender.TimerExpired(1);
    if(status == GrblComm::Status_OK) {
      // Start marker goes first, it isn't a line of the program
      assert(sender.run && comm.messages.size() == 1 && sender.send_line == 0);
      std::string cmd((const char*)comm.messages.back().data() + sizeof(uint32_t));
      assert(cmd.substr(0, cmd.find('\0')) == ";$PROGRAM=START\r");
    } else {
      assert(comm.messages.empty() && sender.send_line == 0);
      assert(sender.run == (status == GrblComm::Status_Cmd_Not_Executed_Yet));
    }
    // Selection follows what controller reports, not what is sent
    assert(sender.text_box.selection == 0);
  }
  // Run is enabled only after an error of the previous command is cleared
  {
    FakeUart wire;
    GrblComm comm;
    setup(comm, wire);
    ProgramSender sender(comm);
    sender.run = false;
    comm.grbl_status = GrblComm::Status_GcodeUnsupportedCommand;
    sender.TimerExpired(1);
    assert(!sender.left_btn.enabled);
    comm.Stop();
    sender.TimerExpired(1);
    assert(sender.left_btn.enabled);
    // A message added line by line(file was refused) isn't a program
    sender.text_box.SetText(nullptr);
    sender.text_box.AddLine("; Line 7 is longer");
    sender.TimerExpired(1);
    assert(!sender.left_btn.enabled);
  }
  std::cout << "Program streaming acknowledgement tests passed\n";
}

// Program sender with a controller on the other end of the wire
struct Rig {
  FakeUart wire;
  GrblComm comm;
  ProgramSender sender;
  std::vector<std::string> sent;
  explicit Rig(const char* program) : sender(comm, program) {
    setup(comm, wire);
    sender.id = 0; // Nothing is sent yet
    // Start marker goes before the first line: not numbered, nothing taken
    // from the program
    assert(tick() && sent.back() == ";$PROGRAM=START\r" && sender.send_line == 0 && sender.mark == ProgramSender::MARK_PROGRAM);
    sent.clear();
  }
  // End marker after the last line, then everything is sent
  bool end() {
    return tick() && (sent.back() == ";$PROGRAM=END\r") && !sender.finished && !tick() && sender.finished;
  }
  // One timer tick. If a command went out it is recorded and acknowledged.
  bool tick() {
    sender.TimerExpired(1);
    if(comm.messages.empty()) return false;
    dispatch(comm);
    sent.emplace_back(wire.outgoing.back().begin(), wire.outgoing.back().end());
    wire.line("ok\n"); comm.PollSerial();
    return true;
  }
  // Status request and the report that answers it. Time goes on by default:
  // request is later than the last "ok" and report is later than request.
  void request(uint32_t ms = 1u) { RtosTick::now += ms; comm.status_tx_timestamp = RtosTick::now; }
  void answer(const std::string& fields, uint32_t ms = 1u) { RtosTick::now += ms; wire.line("<" + fields + ">\n"); comm.PollSerial(); }
  void report(const std::string& fields) { request(); answer(fields); }
};

std::string strip_numbers(const std::string& text) {
  std::vector<char> buf(text.begin(), text.end()); buf.push_back(0);
  ProgramSender::StripLineNumbers(buf.data());
  return buf.data();
}

void line_number_tests() {
  // Program's own line numbers are removed, nothing else is
  assert(strip_numbers("N10 G1 X1") == "G1 X1" && strip_numbers("n5G0X0") == "G0X0");
  assert(strip_numbers("G1 X1 N20 Y2") == "G1 X1 Y2" && strip_numbers("G1X1N20Y2") == "G1X1Y2");
  assert(strip_numbers("/N5 G1 X1") == "/G1 X1");
  for(const char* same : {"G1 X1 ; N5 stays", "(N5) G1 (N7)", "G1 X1 (unclosed N5", "$N0=G54", "  $N1=G20", "#<n1>=5 o<pin2> call",
                          "RETURN ENDIF LN[2] N", "G1 X1 Y2", ""})
    assert(strip_numbers(same) == same);
  assert(strip_numbers("(N5) N6 G1 (N7)") == "(N5) G1 (N7)");
  assert(strip_numbers("N1 G0\r\nN2 G1 ; N3\nN4\n$N1=G20\n(a\nN5 M2") == "G0\r\nG1 ; N3\n\n$N1=G20\n(a\nM2");

  // Command is the line without comments, with its number in front
  auto build = [](const std::string& line, uint32_t number) {
    char cmd[TextBox::MAX_LINE_LEN + 16u];
    return std::string(ProgramSender::BuildCommand(line.c_str(), number, cmd, sizeof(cmd)) ? cmd : "nothing");
  };
  assert(build("G1 X1 F100", 7) == "N7G1 X1 F100\r" && build("G1 X1\r\n", 9) == "N9G1 X1\r");
  assert(build("  G1 X1 ; comment", 7) == "N7G1 X1\r" && build("M70; Save modal state", 1) == "N1M70\r");
  // Comments in parentheses stay: controller handles them. ';' inside them isn't a comment.
  assert(build("G1 (a) X1 (b ; c) Y2 ; d", 12345) == "N12345G1 (a) X1 (b ; c) Y2\r");
  assert(build("G1 X1 (unclosed", 4) == "N4G1 X1 (unclosed\r");
  assert(build("(MSG, Insert tool 3)", 8) == "N8(MSG, Insert tool 3)\r" && build("(only) ", 3) == "N3(only)\r");
  assert(build("/G1 X1", 3) == "/N3G1 X1\r"); // Block delete character stays first
  for(const char* empty : {"; only comment", "", "   ", "/", "/ ; x", "\r\n"}) assert(build(empty, 3) == "nothing");
  // System commands and the program mark aren't g-code: no number, nothing removed
  assert(build("$H ; text", 5) == "$H ; text\r" && build("%", 5) == "%\r" && build("[ESP800]", 5) == "[ESP800]\r");
  // The longest line with the longest number fits. Controller has a limit for the number: no number above it.
  assert(build("/" + std::string(79, 'X'), 9999999u) == "/N9999999" + std::string(79, 'X') + "\r");
  assert(build("(" + std::string(78, 'X') + ")", 9999999u) == "N9999999(" + std::string(78, 'X') + ")\r");
  assert(build("G1 X1", 10000000u) == "G1 X1\r" && build("; x", 10000000u) == "nothing");

  // Program in memory, controller reports line numbers
  {
    std::string program = strip_numbers("N10 G21 ; metric\n; setup\nN30 G1 X1 F100\n\nG1 X2\n$G\nG1 X3 (last)\n");
    Rig r(program.c_str());
    auto& box = r.sender.text_box;
    assert(r.tick() && r.tick() && box.selection == 0);
    r.report("Run|WPos:0,0,0|Ln:1");
    assert(r.tick() && box.selection == 0);
    r.report("Run|WPos:0,0,0|Ln:3");
    assert(r.tick() && box.selection == 2);            // Over the line that wasn't sent
    r.report("Run|WPos:0,0,0|Ln:99");                  // Not a line of this program
    assert(r.tick() && box.selection == 2);
    r.report("Run|WPos:0,0,0|Ln:2");                   // Never back
    assert(r.end() && r.sender.run && box.selection == 2);
    r.report("Run|WPos:0,0,0");                        // A report without the number changes nothing
    assert(!r.tick() && box.selection == 2);
    r.report("Run|WPos:0,0,0|Ln:6");
    assert(!r.tick() && r.sender.run && box.selection == 5);
    r.report("Idle|WPos:0,0,0|Ln:6");
    assert(!r.tick() && !r.sender.run && box.Selected() == "G1 X3 (last)");
    assert((r.sent == std::vector<std::string>{"N1G21\r", "N3G1 X1 F100\r", "N4G1 X2\r", "$G\r", "N6G1 X3 (last)\r", ";$PROGRAM=END\r"}));
  }

  // Program in memory: selection goes to the executed line at once, there is
  // nothing to read
  {
    std::string program;
    for(int i = 1; i <= 20; i++) program += "G1 X" + std::to_string(i) + "\n";
    Rig r(program.c_str());
    for(int i = 0; i < 16; i++) assert(r.tick());
    r.report("Run|WPos:0,0,0|Ln:15");
    assert(r.tick() && r.sender.text_box.selection == 14);
  }

  // Controller reports the number only while something moves: selection waits
  {
    Rig r("G21\nG90\nG1 X1\nG1 X2");
    auto& box = r.sender.text_box;
    assert(r.tick());
    r.report("Idle|WPos:0,0,0");
    assert(r.tick() && r.tick() && box.selection == 0);
    r.report("Run|WPos:0,0,0|Ln:3");
    assert(r.tick() && r.sender.line_mode == ProgramSender::LINE_EXECUTED && box.selection == 2);
    // The last line has no motion and is never reported: it is selected when program has ended
    r.report("Run|WPos:0,0,0|Ln:4");
    assert(r.end() && box.selection == 3);
  }
  {
    Rig r("G1 X1\nG1 X2\nM5\nM30");
    auto& box = r.sender.text_box;
    assert(r.tick() && r.tick());
    r.report("Run|WPos:0,0,0|Ln:2");
    assert(r.tick() && r.tick() && r.end() && box.selection == 1);
    r.report("Idle|WPos:0,0,0");
    assert(!r.tick() && !r.sender.run && box.Selected() == "M30");
  }

  // Controller doesn't report line numbers: selection is the line to send next, as before
  {
    Rig r("G0 X1\nG0 X2\nG0 X3\nM2");
    r.sender.line_mode = ProgramSender::LINE_SENT;
    auto& box = r.sender.text_box;
    assert(r.tick() && box.selection == 1);
    box.selector_fill = 2;                             // As Run sets it for this mode
    r.report("Run|WPos:0,0,0|Ln:1");                   // Whatever it says
    assert(r.tick() && box.selection == 2 && r.tick() && box.selection == 3);
    assert(r.tick() && box.selection == 3 && r.end());
    r.report("Idle|WPos:0,0,0");
    assert(!r.tick() && !r.sender.run && box.selector_fill == 0); // Program has ended: everything is executed
    assert((r.sent == std::vector<std::string>{"N1G0 X1\r", "N2G0 X2\r", "N3G0 X3\r", "N4M2\r", ";$PROGRAM=END\r"}));
  }

  // Number left by a program that ran before isn't taken for this one, even
  // when this one has got that far
  {
    Rig r("G0 X1\nG0 X2\nG0 X3\nG0 X4\nG0 X5");
    auto& box = r.sender.text_box;
    r.report("Idle|WPos:0,0,0|Ln:3");
    assert(r.tick() && r.tick() && r.tick() && r.tick() && r.sender.send_line == 4 && box.selection == 0);
    r.report("Run|WPos:0,0,0|Ln:1");
    assert(r.tick() && box.selection == 0 && r.sender.exec_line == 1);
    r.report("Run|WPos:0,0,0|Ln:3");
    assert(r.end() && box.selection == 2);
  }
  // Nor before the first line of this one is acknowledged
  {
    Rig r("; a\n; b\nG0 X1\nG0 X2");
    r.report("Idle|WPos:0,0,0|Ln:2");
    assert(r.tick() && r.sender.send_line == 3 && r.sender.text_box.selection == 0);
  }

  // Program markers: one pair around every program, the program itself goes
  // out as before - "%" lines too, numbered like any other line. A marker
  // written in the program file is a ';' comment: never sent.
  {
    Rig r("%\nG0 X1\n;$PROGRAM=END\nG0 X2 ;$PROGRAM=START\n % \n");
    auto& box = r.sender.text_box;
    for(int guard = 0; !r.sender.finished && guard < 20; guard++) r.tick();
    // "%" lines go out as they are written, as they always did
    assert((r.sent == std::vector<std::string>{"%\r", "N2G0 X1\r", "N4G0 X2\r", "% \r", ";$PROGRAM=END\r"}));
    assert(r.sender.send_line == 5);
    r.report("Idle|WPos:0,0,0|Ln:4");
    assert(!r.tick() && !r.sender.run && r.sender.exec_line == 5 && box.Selected() == " % ");
  }
  // Empty program: still exactly one pair
  {
    Rig r("; nothing\n");
    assert(r.end() && r.sent == std::vector<std::string>{";$PROGRAM=END\r"});
  }
  // A program that is stopped by an error gets no end marker: a host program
  // must not take the part that was sent as a complete program
  {
    Rig r("G0 X1\nG0 X2\nG0 X3\n");
    assert(r.tick());
    r.sender.TimerExpired(1);
    dispatch(r.comm);
    r.wire.line("error:20\n"); r.comm.PollSerial();
    for(int i = 0; i < 5; i++) r.sender.TimerExpired(1);
    assert(!r.sender.run && r.sender.finished && r.comm.messages.empty() && r.sender.msg_box.shown == 1);
    std::string last(r.wire.outgoing.back().begin(), r.wire.outgoing.back().end());
    assert(last == "N2G0 X2\r");
  }
  // Streamed from SD card: the same
  {
    Rig r(nullptr);
    File disp;
    r.sender.p_send = nullptr;
    r.sender.SDFile.data = disp.data = "%\nO1000 (name)\nG0 X1\n%\n";
    r.sender.p_disp_file = &disp;
    for(int guard = 0; !r.sender.finished && guard < 20; guard++) r.tick();
    assert((r.sent == std::vector<std::string>{"%\r", "N2O1000 (name)\r", "N3G0 X1\r", "%\r", ";$PROGRAM=END\r"}) && r.sender.send_line == 4);
  }

  // The only numbered line is the last one: no command is sent after it
  {
    Rig r("$H\n$G\nG0 X1\n");
    auto& box = r.sender.text_box;
    assert(r.tick() && r.tick() && r.tick() && r.end() && box.selection == 0);
    r.report("Idle|WPos:0,0,0|Ln:3");
    assert(!r.tick() && !r.sender.run && r.sender.line_mode == ProgramSender::LINE_EXECUTED && box.Selected() == "G0 X1");
  }

  // Streamed program: text box holds only the visible lines and is fed from
  // the second position in the file, which follows the executed line
  const std::string file = "N1 G21\nG0 X0\n\n; note\nG1 X1\nG1 X2\nN70 G1 X3\nG1 X4\nG1 X5\nG1 X6\nG1 X7\nM2\n";
  const std::vector<std::string> shown = {"G21", "G0 X0", "", "; note", "G1 X1", "G1 X2", "G1 X3", "G1 X4", "G1 X5", "G1 X6", "G1 X7", "M2"};
  const std::vector<std::string> commands = {"N1G21\r", "N2G0 X0\r", "N5G1 X1\r", "N6G1 X2\r", "N7G1 X3\r", "N8G1 X4\r", "N9G1 X5\r",
                                             "N10G1 X6\r", "N11G1 X7\r", "N12M2\r", ";$PROGRAM=END\r"};
  auto open = [&](Rig& r, File& disp) {
    r.sender.text_box.SetText(nullptr);
    r.sender.p_send = nullptr;
    r.sender.SDFile.data = disp.data = file;
    r.sender.p_disp_file = &disp;
    // As the open handler does: the first screen of lines
    for(int i = 0; i < r.sender.text_box.GetNumberOfVisibleLines(); i++) {
      char str[128];
      assert(f_gets(str, sizeof(str), &disp));
      ProgramSender::StripLineNumbers(str);
      r.sender.text_box.AddLine(str);
    }
  };
  // Run the program with controller executing the line sent three commands ago
  auto run = [&](Rig& r) {
    for(int guard = 0; r.sender.run && guard < 100; guard++) {
      // Tick takes the report of the previous round, then sends
      bool sent = r.tick();
      // What is selected is the line controller executes
      if(r.sender.line_mode == ProgramSender::LINE_EXECUTED && r.sender.exec_line != 0 && !r.sender.disp_end)
        assert(r.sender.shown_line == r.sender.exec_line && r.sender.text_box.Selected() == shown[r.sender.exec_line - 1]);
      uint32_t executed = (r.sent.size() > 3) ? strtoul(r.sent[r.sent.size() - 3].c_str() + 1, nullptr, 10) : 1;
      if(!sent) executed = 12;
      r.report(std::string(sent ? "Run" : "Idle") + "|WPos:0,0,0|Ln:" + std::to_string(executed));
    }
    assert(!r.sender.run);
  };
  {
    Rig r(nullptr); File disp; open(r, disp);
    run(r);
    assert(r.sent == commands && r.sender.exec_line == 12 && r.sender.text_box.Selected() == "M2" && r.sender.msg_box.shown == 0);
  }
  // SD card fails on the position that feeds the text box: it is only the
  // picture, program goes on to the end
  {
    Rig r(nullptr); File disp; open(r, disp);
    disp.fail_after = 3;
    run(r);
    assert(r.sent == commands && r.sender.disp_end && r.sender.msg_box.shown == 0);
  }
  // It fails on the position lines are sent from: program is stopped and operator is told
  {
    Rig r(nullptr); File disp; open(r, disp);
    r.sender.SDFile.fail_after = 6;
    run(r);
    assert(r.sent.size() == 4 && r.sent.back() == "N6G1 X2\r" && r.sender.finished && r.sender.msg_box.shown == 1);
    assert(r.sender.text_box.Selected() == shown[r.sender.exec_line - 1]);
  }
  // It fails on the very first line
  {
    Rig r(nullptr); File disp; open(r, disp);
    r.sender.SDFile.fail_after = 0;
    assert(!r.tick() && r.sender.finished && r.sender.msg_box.shown == 1);
    assert(r.sender.text_box.selection == 0 && r.sender.text_box.Selected() == shown[0]);
  }
  std::cout << "Program line number and executed line tests passed\n";
}

// Manual tool change(M6): controller stops reading input before the "ok" for
// M6, the next line waits unanswered until cycle start. CMD_TOOL_ACK puts the
// input received before it aside, anything after it is executed at once.
void tool_change_tests() {
  const std::vector<uint8_t> ack{GrblComm::CMD_TOOL_ACK};
  // Sender runs one tick, whatever it queued goes out in queue order
  auto step = [](Rig& r) {
    r.sender.TimerExpired(1);
    while(!r.comm.messages.empty()) dispatch(r.comm);
  };
  auto ok = [](Rig& r) { r.wire.line("ok\n"); r.comm.PollSerial(); };
  auto last = [](Rig& r) { return std::string(r.wire.outgoing.back().begin(), r.wire.outgoing.back().end()); };
  // "ok" for M6 comes first: the next line is sent, it is in controller's
  // buffer before the ack
  {
    Rig r("G0 X1\nM6 T2\nG0 X2\nM6 T3\nG0 X3");
    assert(r.tick() && r.tick() && r.sent.back() == "N2M6 T2\r");
    r.report("Run|WPos:0,0,0");
    step(r);
    assert(last(r) == "N3G0 X2\r");
    size_t count = r.wire.outgoing.size();
    r.report("Tool|WPos:0,0,0");
    step(r);
    assert(r.wire.outgoing.size() == count + 1 && r.wire.outgoing.back() == ack);
    // Once per tool change, nothing else while it lasts
    for(int i = 0; i < 5; i++) { r.report("Tool|WPos:0,0,0"); step(r); }
    assert(r.wire.outgoing.size() == count + 1 && r.sender.run);
    // Cycle start: the line is executed, streaming goes on
    r.report("Run|WPos:0,0,0");
    step(r);
    assert(r.wire.outgoing.size() == count + 1);
    ok(r);
    step(r);
    assert(last(r) == "N4M6 T3\r");
    // Next tool change: Tool before the "ok" for M6. Acknowledged at once:
    // nothing after M6 is in controller's buffer.
    count = r.wire.outgoing.size();
    r.report("Tool|WPos:0,0,0");
    step(r);
    assert(r.wire.outgoing.size() == count + 1 && r.wire.outgoing.back() == ack);
    // "ok" for M6 now: the next line waits for the end of the tool change,
    // after the ack controller would execute it at once
    ok(r);
    for(int i = 0; i < 5; i++) { r.report("Tool|WPos:0,0,0"); step(r); }
    assert(r.wire.outgoing.size() == count + 1 && r.sender.run && r.sender.send_line == 4);
    r.report("Idle|WPos:0,0,0");
    step(r);
    assert(last(r) == "N5G0 X3\r");
    ok(r);
    assert(r.end());
    r.report("Idle|WPos:0,0,0");
    assert(!r.tick() && !r.sender.run);
  }
  // Line queued before Tool is seen goes out before the ack: ack isn't
  // priority. Stop or Reset still overtakes both.
  {
    Rig r("M6 T2\nG0 X2");
    assert(r.tick() && r.sent.back() == "N1M6 T2\r");
    r.report("Run|WPos:0,0,0");
    r.sender.TimerExpired(1);
    r.report("Tool|WPos:0,0,0");
    r.sender.TimerExpired(1);
    assert(r.comm.messages.size() == 2);
    size_t count = r.wire.outgoing.size();
    while(!r.comm.messages.empty()) dispatch(r.comm);
    assert(r.wire.outgoing.size() == count + 2 && r.wire.outgoing[count] == std::vector<uint8_t>({'N','2','G','0',' ','X','2','\r'}) && r.wire.outgoing.back() == ack);
    assert(r.comm.SendRealTimeCmd('!').IsGood() && r.comm.SendRealTimeCmd(GrblComm::CMD_TOOL_ACK, false).IsGood() && r.comm.SendRealTimeCmd(0x18).IsGood());
    dispatch(r.comm);
    assert(r.wire.outgoing.back() == std::vector<uint8_t>{0x18});
    r.comm.messages.clear();
  }
  // M6 is the last line: the end marker waits like a line
  {
    Rig r("G0 X1\nM6 T2");
    assert(r.tick() && r.tick() && r.sent.back() == "N2M6 T2\r");
    r.report("Tool|WPos:0,0,0");
    step(r);
    assert(r.wire.outgoing.back() == ack && !r.sender.finished);
    r.report("Idle|WPos:0,0,0");
    assert(r.end());
    r.report("Idle|WPos:0,0,0");
    assert(!r.tick() && !r.sender.run);
  }
  // Stop during the tool change ends the program, nothing more is sent
  {
    Rig r("M6 T2\nG0 X2\nG0 X3");
    assert(r.tick());
    r.report("Run|WPos:0,0,0");
    step(r);
    r.report("Tool|WPos:0,0,0");
    step(r);
    assert(r.wire.outgoing.back() == ack);
    r.comm.Stop();
    dispatch(r.comm);
    size_t count = r.wire.outgoing.size();
    r.report("Idle|WPos:0,0,0");
    step(r);
    assert(!r.sender.run && r.wire.outgoing.size() == count);
  }
  // Not in control: no ack, the program is stopped as in any other state
  {
    Rig r("M6 T2\nG0 X2");
    assert(r.tick());
    r.comm.grbl_mpgMode = false;
    r.report("Tool|WPos:0,0,0");
    size_t count = r.wire.outgoing.size();
    r.sender.TimerExpired(1);
    assert(r.comm.messages.empty() && r.wire.outgoing.size() == count && !r.sender.run);
  }
  // Run starts without a tool change acknowledged
  {
    Rig r("M6 T2");
    assert(!r.sender.tool_ack);
  }
  std::cout << "Tool change tests passed\n";
}

// Interpreter output callback: appends to a std::string. Stops the script when
// the string reaches the limit, like a full buffer on the pendant.
struct Output {
  std::string text;
  size_t limit = 4096;
  int calls = 0;
  static bool Append(void* obj_ptr, const char* fmt, va_list args) {
    Output& out = *static_cast<Output*>(obj_ptr);
    char buf[256];
    int len = vsnprintf(buf, sizeof(buf), fmt, args);
    out.calls++;
    if(len < 0 || len >= (int)sizeof(buf) || out.text.size() + len > out.limit) return false;
    out.text.append(buf, len);
    return true;
  }
};

// Host functions for the interpreter tests
static bool HostTwice(void*, const int* args, int count, int& ret) { assert(count == 1); ret = args[0] * 2; return true; }
static bool HostSum(void* obj, const int* args, int count, int& ret) { assert(obj == (void*)&HostSum); ret = 0; for(int i = 0; i < count; i++) ret += args[i]; return true; }
static bool HostFail(void*, const int*, int, int& ret) { ret = 0; return false; }
static const LittleC::HostFunctionDesc HOST_TEST[] = {{"twice", HostTwice, 1}, {"sum3", HostSum, 3}, {"fail", HostFail}};

// Host functions of every kind and result type. obj_ptr is the interpreter,
// for GetString().
static std::string host_log;
static bool HostLog(void* obj, const int* args, int count, int& ret) { // typed, any count
  char text[64];
  for(int i = 0; i < count; i++) {
    int value = args[2 * i], type = args[2 * i + 1];
    if(type == LittleC::T_STR) { assert(static_cast<LittleC*>(obj)->GetString(value, text, sizeof(text)) >= 0); host_log += std::string("s:") + text; }
    else host_log += std::string(type == LittleC::T_CHAR ? "c:" : type == LittleC::T_INT ? "i:" : "f" + std::to_string(type - LittleC::T_INT) + ":") + std::to_string(value);
    host_log += " ";
  }
  ret = count;
  return true;
}
static bool HostMax(void*, const int* args, int count, int& ret) { // int values, any count
  ret = count ? args[0] : 0;
  for(int i = 1; i < count; i++) if(args[i] > ret) ret = args[i];
  return true;
}
static bool HostLen(void* obj, const int* args, int count, int& ret) { // one string
  char text[4];
  assert(count == 1);
  ret = static_cast<LittleC*>(obj)->GetString(args[0], text, sizeof(text)); // cut to 3 characters
  host_log += std::string("len:") + text + " ";
  return ret >= 0;
}
static bool HostChar(void*, const int* args, int, int& ret) { ret = args[0] + 256 + 1; return true; } // char result
static bool HostVoid(void*, const int* args, int, int& ret) { host_log += "void:" + std::to_string(args[0]) + " "; ret = 99; return true; }
static bool HostFixed(void*, const int* args, int, int& ret) { ret = args[0] * 1000 + 250; return true; } // fp3 result
static const LittleC::HostFunctionDesc HOST_KINDS[] = {
  {"log", HostLog, LittleC::ANY_ARGS, LittleC::ARGS_TYPED, LittleC::T_INT},
  {"maxof", HostMax, LittleC::ANY_ARGS},
  {"len", HostLen, 1, LittleC::ARGS_STRING},
  {"next", HostChar, 1, LittleC::ARGS_VALUES, LittleC::T_CHAR},
  {"note", HostVoid, 1, LittleC::ARGS_VALUES, LittleC::T_VOID},
  {"mm", HostFixed, 1, LittleC::ARGS_VALUES, LittleC::T_FP3},
  {"bad", HostFixed, 1, LittleC::ARGS_VALUES, LittleC::T_STR}};

void interpreter_tests() {
  LittleC interpreter;
  Output out;
  interpreter.SetOutput(Output::Append, &out);
  interpreter.SetHostFunctions(HOST_TEST, 3, (void*)&HostSum);
  std::vector<char> program;
  // Buffer of exactly the required size: AddressSanitizer catches any write past it
  void* buf = nullptr;
  int size = 0;
  auto release = [&]() { ::operator delete(buf); buf = nullptr; };
  auto error = [&]() { return std::string(interpreter.GetErrorText() ? interpreter.GetErrorText() : ""); };
  auto line = [&]() { return interpreter.GetErrorLinePtr() ? std::string(interpreter.GetErrorLinePtr(), interpreter.GetErrorLineLen()) : std::string("<none>"); };
  // Required size, buffer, compile: false on any error
  auto load = [&](const std::string& source) {
    program.assign(source.begin(), source.end()); program.push_back(0);
    interpreter.SetPgmBuffer(program.data(), program.size());
    out.text.clear(); out.calls = 0; host_log.clear();
    release();
    size = interpreter.CalculateRequiredSize();
    bool ok = (size != 0);
    if(ok) {
      buf = ::operator new(size);
      ok = interpreter.Compile(buf, size);
    }
    return ok;
  };
  int failures = 0;
  auto fail = [&](const std::string& source, const std::string& actual) {
    std::cerr << "Script failed: " << source << "\nActual: " << actual << " | " << error() << " | line " << interpreter.GetErrorLine() << ": " << line() << '\n';
    failures++;
  };
  // Runs main() in slices of VM instructions(1 pauses before every one)
  // until it ends, or stops it after about 4,000,000 instructions: the error
  // is then "<running>"
  std::string run_error;
  auto exec = [&](uint32_t slice) {
    bool ok = interpreter.Execute(slice);
    uint32_t used = slice;
    while(ok && interpreter.IsRunning() && (used < 4000000u)) {
      ok = interpreter.Continue(slice);
      used += slice;
    }
    run_error = interpreter.IsRunning() ? "<running>" : error();
    return ok && !interpreter.IsRunning();
  };
  // Expected output, or expected error of compiling or running: once in
  // slices of 1 unit and once in slices of 1000, the same both times
  auto run = [&](const std::string& source, bool expected, const std::string& output) {
    for(uint32_t slice : {1u, 1000u}) {
      bool success = load(source) && exec(slice);
      if(!interpreter.IsRunning()) run_error = error();
      if(success != expected || (expected ? (out.text != output || interpreter.GetErrorText() != nullptr) : run_error != output)) fail(source, out.text);
    }
  };
  // Expected error with its line and the line up to the error position
  auto err = [&](const std::string& source, const std::string& message, int line_number, const std::string& text) {
    for(uint32_t slice : {1u, 1000u}) {
      bool success = load(source) && exec(slice);
      if(success || error() != message || interpreter.GetErrorLine() != line_number || line() != text) fail(source, out.text);
    }
  };

  // Control flow
  run("int f(){switch(1){case 1:return 7;print(99);break;}return 9;}main(){print(f());}", true, "7");
  run("main(){switch(1){case 1:{print(1);break;print(9);}print(8);}print(2);}", true, "12");
  run("main(){switch(1){case 1:print(1);case 2:print(2);break;default:print(9);}print(3);}", true, "123");
  run("main(){switch(3){case 1:print(9);break;default:print(1);}print(2);}", true, "12");
  run("main(){for(int i=0;i<3;i++){switch(i){case 1:continue;default:print(i);}print(9);}}", true, "0929");
  run("main(){switch(1){case 1:print(1/0);print(9);break;}}", false, "Division by zero");
  run("main(){int i;for(i=0;i<5;i++){switch(i){default:print(i);case 2:continue;case 3:break;}print(i);}}", true, "0134");
  run("main(){switch(5){case 1:print(1);}print(2);}", true, "2");
  run("main(){switch(2){default:print(0);case 1:print(1);break;case 2:print(2);}}", true, "2");
  run("main(){switch(7){default:print(0);case 1:print(1);break;case 2:print(2);}}", true, "01");
  run("main(){switch(-3){case 1+2:print(1);break;case -3:print(2);break;case 'a':print(3);}}", true, "2");
  run("main(){switch(97){case 1?2:3:print(1);break;case 'a':print(3);}}", true, "3");
  run("main(){int i=0;while(1){switch(i){case 0:i++;continue;}break;}print(i);}", true, "1");
  run("main(){int i=0;do{i++;if(i<3)continue;print(i);}while(i<5);}", true, "345");
  run("main(){int i,j;for(i=0,j=10;i<j;i+=3,j-=3)print(i,\" \",j,\" \");}", true, "0 10 3 7 ");
  run("main(){int i=0;for(;;){if(++i>3)break;}print(i);}", true, "4");
  run("main(){int i=0;for(;i<3;)i++;print(i);}", true, "3");
  run("main(){int s=0;for(int i=0;i<10;i++){if(i%2)continue;s+=i;}print(s);}", true, "20");
  run("main(){for(int i=0;i<2;i++)for(int j=0;j<2;j++)print(i,j);}", true, "00011011");
  run("main(){int n=0;while(n<5)n++;do n--;while(n>2);print(n);}", true, "2");
  run("main(){if(0)print(1);else if(0)print(2);else print(3);if(1)if(0)print(4);else print(5);}", true, "35");
  run("main(){while(1){}}", false, "<running>");
  run("main(){for(;;){}}", false, "<running>");
  run("main(){do {} while(1);}", false, "<running>");
  run("main(){while(1){switch(1){case 1:continue;}}}", false, "<running>");
  run("int f(){return f()+1;}main(){f();}", false, "Script stack overflow");
  run("main(){print(42);}", true, "42"); // A failed run must not poison the next one.
  {
    load("int loop=0; int f(){while(loop){} return 1;} int g=f(); main(){print(g);}");
    assert(interpreter.GetErrorText() == nullptr);
    assert(interpreter.SetGlobalVariableValue(0, 1));
    assert(!interpreter.ResetGlobalVariableValue(1));
    assert(error() == "Script execution limit exceeded");
    assert(interpreter.SetGlobalVariableValue(0, 0));
    assert(interpreter.ResetGlobalVariableValue(1));
    assert(interpreter.GetErrorText() == nullptr);
    // Every initializer has a budget of its own: two that take more than
    // half of it each(about 7 instructions an iteration) compile
    assert(load("int f(int n){int i=0;while(i<n)i++;return i;} int a=f(85000); int b=f(85000); main(){print(a+b);}"));
    assert(interpreter.Execute() && out.text == "170000");
    assert(!load("int f(int n){int i=0;while(i<n)i++;return i;} int a=f(150000); main(){}"));
    assert(error() == "Script execution limit exceeded");
    assert(load("int loop=0; int f(){while(loop){} return 1;} int g=f(); main(){print(g);}"));
    // A runaway global initializer must also stop while compiling.
    std::string source(program.data());
    source[9] = '1'; // Change the source initializer loop=0 to loop=1.
    assert(!load(source));
    assert(error() == "Script execution limit exceeded");
    assert(interpreter.GetGlobalVariablesCnt() == 0); // Not compiled: no parameters
  }
  std::cout << "Interpreter control-flow and execution-budget tests passed\n";

  // Script text is never a format string
  run("main(){print(\"100%d %s %n\");puts(\"a%%b\");putch(37);}", true, "100%d %s %na%%b\n%");
  // Every output function and argument type
  run("main(){char c=65;print(\"G1 X\",12,\" \",c);println();println(-3);putch(66);}", true, "G1 X12 A\n-3\nB");
  run("main(){print(putch(67)+1);}", true, "C68");
  run("main(){println(\"a\", 1, 'b');println();print(\"x\");}", true, "a1b\n\nx");
  run("main(){print(1 ? \"G3\" : \"G2\", 0 ? \"G3\" : \"G2\");}", true, "G3G2");
  // Fixed-point: sign, integer part, exactly N decimals; every N, INT_MIN
  run("main(){print(fp3(-1234),\" \",fp2(5),\" \",fp2(-5),\" \",fp1(7),\" \",fp3(-50),\" \",fp3(-1500),\" \",fp3(0));}", true, "-1.234 0.05 -0.05 0.7 -0.050 -1.500 0.000");
  run("main(){int m=-2147483647-1;print(fp1(m),\" \",fp2(m),\" \",fp3(m),\" \",fp4(m),\" \",fp5(m),\" \",fp6(m),\" \",fp7(m),\" \",fp8(m),\" \",fp9(m));}", true,
      "-214748364.8 -21474836.48 -2147483.648 -214748.3648 -21474.83648 -2147.483648 -214.7483648 -21.47483648 -2.147483648");
  run("main(){int m=2147483647;print(fp9(m),\" \",fp9(1),\" \",fp9(-1),\" \",fp5(-99999),\" \",fp4(10000),\" \",fp6(-1000000));}", true,
      "2.147483647 0.000000001 -0.000000001 -0.99999 1.0000 -1.000000");
  run("main(){char c=-5;print(fp1(c),\" \",fp3(2*3));}", true, "-0.5 0.006");
  run("main(){int d=1;print(d ? fp2(150) : fp2(-1));}", true, "1.50");
  // fpN() only in print()
  run("main(){fp3(1);}", false, "Type mismatch");
  run("main(){int a;a=fp3(1);}", false, "Type mismatch");
  run("int a=fp1(1);main(){}", false, "Type mismatch");
  run("main(){print(abs(fp3(1)));}", false, "Type mismatch");
  run("main(){print(fp3(1)+1);}", false, "Type mismatch");
  run("main(){print(1 ? fp3(1) : fp2(1));}", false, "Type mismatch");
  run("main(){print(1 ? fp3(1) : 1);}", false, "Type mismatch");
  run("main(){print(1 ? fp3(1) : \"x\");}", false, "Type mismatch");
  run("main(){print(fp3(1,2));}", false, "Parameter error");
  run("main(){print(fp0(1));}", false, "Function undefined");
  run("main(){printfp(1,1000);}", false, "Function undefined"); // Removed
  // Host stops the output: execution stops at once with its own error
  out.limit = 4;
  run("main(){print(\"abc\");print(\"de\");print(\"f\");}", false, "Output aborted");
  assert(out.text == "abc" && out.calls == 2);
  out.limit = 4096;
  // Long string literals go out in pieces of at most 100 characters
  {
    std::string s(250, 'x');
    s[99] = 'a'; s[100] = 'b';
    run("main(){print(\"" + s + "\");}", true, s);
    assert(out.calls == 3);
    run("main(){puts(\"" + s + "\");}", true, s + "\n");
  }
  // No callback: output is discarded, the script still runs
  interpreter.SetOutput(nullptr, nullptr);
  run("main(){print(1/1);}", true, "");
  run("main(){print(1/0);}", false, "Division by zero");
  interpreter.SetOutput(Output::Append, &out);
  // Errors: line starts from 1, any newline style, the line is shown up to the error
  for(const char* nl : {"\n", "\r\n", "\r"}) {
    std::string n = nl;
    err("main()" + n + "{" + n + "  print(1/0);" + n + "}" + n, "Division by zero", 3, "print(1/0");
    err("main()" + n + "{" + n + "  print(1)" + n, "Unbalanced braces", 4, "");
    err("// c" + n + "main()" + n + "{" + n + "  int a = 1;" + n + "  a = a +" + n + "  ;" + n + "}" + n, "Syntax error", 6, ";");
  }
  err("main(){print(1/0);}", "Division by zero", 1, "main(){print(1/0");
  // No main(): error has no position
  run("int x = 5;", false, "main() not found");
  assert(interpreter.GetErrorLinePtr() == nullptr);
  std::cout << "Interpreter output callback and error reporting tests passed\n";

  // Operators: C precedence, associativity, short circuit
  run("main(){print(2+3*4,\" \",(2+3)*4,\" \",10-3-2,\" \",100/10/5,\" \",7%4*2,\" \",-2*3,\" \",!0+1,\" \",- -3,\" \",+4);}", true, "14 20 5 2 6 -6 2 3 4");
  run("main(){print(0&&0||1, 1||0&&0, 0||1&&0, 3>2>1, 1<2<3, 2==2==1, 1!=2, 3>=3, 3<=2);}", true, "110011110");
  run("int c=0;int f(){c++;return 1;}main(){print(0&&f(),c,1||f(),c,1&&f(),c,0||f(),c);}", true, "00101112");
  run("main(){print(5&&7, 0||-3, !5, !!5);}", true, "1101");
  run("main(){int a,b;a=b=5;print(a,b);a+=b-=2;print(a,b);}", true, "5583");
  run("main(){print(1?2:0?3:4, 0?1:0?2:3, 0?1:2+3);}", true, "235");
  run("main(){int a=7;a*=2;a/=3;a%=3;print(a);a-=5;print(a);}", true, "1-4");
  run("main(){int a=5;print(a++,a,a--,a,++a,--a);}", true, "566565");
  run("int g=1;main(){g++;++g;print(g--,g);}", true, "32");
  run("main(){print((1,2),\" \");int a=(3,4);print(a);}", true, "2 4");
  run("main(){int a,b;a=(b=3,b+1);print(a,b);}", true, "43");
  run("main(){print(7/-2,\" \",7%-2,\" \",-7/2,\" \",-7%2);}", true, "-3 1 -3 -1");
  // int overflow wraps, INT_MIN / -1 and % -1 are defined
  run("main(){int m=2147483647;print(m+1,\" \",m*2,\" \",-m-2);}", true, "-2147483648 -2 2147483647");
  run("main(){int m=-2147483647-1;print(m/-1,\" \",m%-1,\" \",-m,\" \",abs(m),\" \",m*-1,\" \",m-1);}", true, "-2147483648 0 -2147483648 -2147483648 -2147483648 2147483647");
  // Math built-ins
  run("main(){print(sqrt(0),\" \",sqrt(15),\" \",sqrt(16),\" \",sqrt(-4),\" \",sqrt(2147483647));}", true, "0 3 4 0 46340");
  // muldiv(): 64 bit product, rounded to nearest, halves away from zero
  run("main(){print(muldiv(100000,100000,1000),\" \",muldiv(7,1,2),\" \",muldiv(-7,1,2),\" \",muldiv(7,1,-2),\" \",muldiv(5,1,3),\" \",muldiv(2147483647,2147483647,2147483647));}", true, "10000000 4 -4 -4 2 2147483647");
  run("main(){print(muldiv(-2147483647-1,-1,1));}", false, "Result out of range");
  run("main(){print(muldiv(1,2,0));}", false, "Division by zero");
  // hypot(): no overflow of the squares, rounded
  run("main(){print(hypot(3,4),\" \",hypot(-3,-4),\" \",hypot(0,0),\" \",hypot(1,1),\" \",hypot(100000,100000),\" \",hypot(2147483647,0));}", true, "5 5 0 1 141421 2147483647");
  run("main(){print(hypot(2000000000,2000000000));}", false, "Result out of range");
  // sinr(), cosr(): r * sin/cos of millidegrees, any angle
  run("main(){print(sinr(1000,30000),\" \",cosr(1000,60000),\" \",sinr(1000,90000),\" \",cosr(1000,90000),\" \",cosr(1000,180000),\" \",sinr(1000,-90000),\" \",sinr(1000,450000),\" \",cosr(-1000,0));}", true, "500 500 1000 0 -1000 -1000 1000 -1000");
  run("main(){print(sinr(2147483647,90000),\" \",cosr(2147483647,0),\" \",sinr(1000000,45000),\" \",sinr(1000,-2147483647-1),\" \",cosr(-2147483647-1,90000));}", true, "2147483647 2147483647 707107 -994 0");
  run("main(){print(cosr(-2147483647-1,180000));}", false, "Result out of range");
  // atan2(y, x): millidegrees, -179999...180000
  run("main(){print(atan2(0,1),\" \",atan2(1,1),\" \",atan2(1,0),\" \",atan2(0,-1),\" \",atan2(-1,-1),\" \",atan2(-1,0),\" \",atan2(0,0),\" \",atan2(577350,1000000));}", true, "0 45000 90000 180000 -135000 -90000 0 30000");
  run("main(){print(atan2(-2147483647-1,-2147483647-1),\" \",atan2(2147483647,-2147483647-1),\" \",atan2(-1,-2147483647));}", true, "-135000 135000 180000");
  // min(), max(), clamp()
  run("main(){print(min(3,-5),\" \",max(3,-5),\" \",clamp(7,0,5),\" \",clamp(-7,0,5),\" \",clamp(3,0,5),\" \",clamp(9,4,4));}", true, "-5 3 5 0 3 4");
  // Limits the wrong way round stop the script, with the line
  err("main()\n{\n  int lo = 5;\n  print(clamp(3, lo, 0));\n}\n", "Clamp limits reversed", 4, "print(clamp(3, lo, 0)");
  run("main(){print(min(1));}", false, "Parameter error");
  run("main(){int a=1;a/=0;}", false, "Division by zero");
  run("main(){int a=1;a%=0;}", false, "Division by zero");
  run("main(){print(5%0);}", false, "Division by zero");
  // Expression types: only char variables, constants, calls and assignments are char
  run("main(){char c=65;print(c,c+0,'B','B'+0,(c),c=67,-c,+c,c++,c);}", true, "A65B66AC-6767CD");
  run("char f(){return 68;}main(){print(f(),f()+0);}", true, "D68");
  run("main(){char c=65;print(1?c:'x',1?c:0,0?c:'x');}", true, "A65x");
  run("char g=66;main(){print(g,g+0);g='Z';print(g);}", true, "B66Z");
  // char is signed 8 bit everywhere
  run("main(){char c=200;print(c+0);c=127;c++;print(\" \",c+0);c=255;c++;print(\" \",c+0);c=-129;print(\" \",c+0);}", true, "-56 -128 0 127");
  run("int f(char c){return c;}main(){print(f(300),\" \",f(-1),\" \",f(128));}", true, "44 -1 -128");
  run("char f(){return 300;}main(){print(f()+0);}", true, "44");
  run("char g=1000;main(){print(g+0);}", true, "-24");
  // Escapes
  run("main(){print(\"a\\tb\\\\c\\\"d\\'e\\rf\\n\");}", true, "a\tb\\c\"d'e\rf\n");
  run("main(){print('\\n'+0,'\\t'+0,'\\''+0,'\\\\'+0,'\"'+0,'a'+0);}", true, "10939923497");
  run("main(){print(\"\\q\");}", false, "Unknown escape");
  run("main(){print('\\0');}", false, "Unknown escape");
  run("main(){print(\"abc);}", false, "Closing quote expected");
  run("main(){print(\"ab\nc\");}", false, "Closing quote expected");
  run("main(){print('ab');}", false, "Closing quote expected");
  run("main(){print('');}", false, "Syntax error");
  run("main(){print('a);}", false, "Closing quote expected");
  // Number literals: decimal and hexadecimal, a leading zero is still decimal
  run("main(){print(0x10,\" \",0XfF,\" \",010,\" \",0x7FFFFFFF,\" \",2147483647,\" \",0);}", true, "16 255 10 2147483647 2147483647 0");
  run("main(){print(2147483648);}", false, "Number too big");
  run("main(){print(0x80000000);}", false, "Number too big");
  run("main(){print(99999999999);}", false, "Number too big");
  run("main(){print(0x);}", false, "Syntax error");
  run("main(){print(12ab);}", false, "Syntax error");
  // Identifiers: underscore, case sensitive, any length
  run("int _a1=1,A=2,a=3;int a_very_long_name_that_goes_on_and_on_and_on_for_more_than_eighty_characters_in_total_x=4;"
      "main(){print(_a1,A,a,a_very_long_name_that_goes_on_and_on_and_on_for_more_than_eighty_characters_in_total_x);}", true, "1234");
  // Bit operators are a clear error
  for(const char* op : {"&", "|", "^", "<<", ">>"}) run(std::string("main(){print(1") + op + "2);}", false, "Bit operators not supported");
  run("main(){print(~1);}", false, "Bit operators not supported");
  run("main(){int a=1;a&=1;}", false, "Bit operators not supported");
  run("main(){print(1);}#", false, "Directive not on its own line");
  run("main(){print(1);}\n#", false, "Unknown directive");
  run("main(){print(1);}\n@", false, "Syntax error");
  // Comments
  run("/* a\n b */main(){// x\nprint(1/**/+/* */2);}// end", true, "3");
  run("main(){print(1);}/* open", false, "Comment not closed");
  // Arguments are evaluated before print() prints, like printf()
  run("int f(){print(\"B\");return 1;}main(){print(\"A\",f());}", true, "BA1");
  run("int f(int a){putch(a);return a;}main(){println(f(65),f(66));}", true, "AB6566\n");
  std::cout << "Interpreter operator and literal tests passed\n";

  // Functions: forward calls, recursion, return values
  run("#recursion_depth 5\nmain(){print(f(5));}int f(int n){return n<2?1:n*f(n-1);}", true, "120");
  run("#recursion_depth 15\nint fib(int n){if(n<2)return n;return fib(n-1)+fib(n-2);}main(){print(fib(15));}", true, "610");
  run("int f(){}int g(){return;}main(){print(f(),g());}", true, "00");
  run("void f(){print(1);return;print(2);}main(){f();print(3);return;print(4);}", true, "13");
  run("int f(int a,int b,int c){return a*100+b*10+c;}main(){print(f(1,2,3));}", true, "123");
  run("int f(void){return 3;}main(){print(f());}", true, "3");
  run("int a=5;int f(int a){a++;return a;}main(){print(f(1),a);{int a=7;print(a);}print(a);}", true, "2575");
  run("main(){int x=1;{int x=2;{int x=3;print(x);}print(x);}print(x);}", true, "321");
  run("main(){for(int i=0;i<2;i++){int a;print(a);a=5;}}", true, "00"); // A local is zeroed by its declaration
  run("main(){for(int i=0;i<2;i++)print(i);for(int i=5;i<6;i++)print(i);}", true, "015");
  run("int i=9;main(){for(int i=0;i<1;i++);print(i);}", true, "9");
  // Host functions
  run("main(){print(twice(21),\" \",sum3(1,2,3),\" \",twice(twice(2)));}", true, "42 6 8");
  run("main(){twice();}", false, "Parameter error");
  run("main(){sum3(1,2);}", false, "Parameter error");
  run("main(){fail();}", false, "Function failed");
  run("int twice(int x){return x;}main(){}", false, "Duplicate function name");
  run("int print(){return 1;}main(){}", false, "Duplicate function name");
  // Host functions of every kind and result type
  interpreter.SetHostFunctions(HOST_KINDS, sizeof(HOST_KINDS) / sizeof(HOST_KINDS[0]), &interpreter);
  host_log.clear();
  run("main(){char c='x';int n=log(1,c,\"a\\tb\",fp2(-5),c+1);print(n);}", true, "5");
  assert(host_log == "i:1 c:120 s:a\tb f2:-5 i:121 ");
  run("main(){print(log(),maxof(),maxof(3),maxof(4,9,-2));}", true, "0039");
  host_log.clear();
  run("main(){int d=1;print(len(\"abcdef\"),len(d?\"xy\":\"z\"));}", true, "62");
  assert(host_log == "len:abc len:xy ");
  run("main(){print(next('a'),next(255)+0);}", true, "b0");
  host_log.clear();
  run("main(){note(5);}", true, "");
  assert(host_log == "void:5 ");
  run("main(){print(mm(2));}", true, "2.250");
  run("main(){int a=note(1);}", false, "Void value used");
  run("main(){int a=mm(1);}", false, "Type mismatch");
  run("main(){len(1);}", false, "Parameter error");
  run("main(){log(note(1));}", false, "Void value used");
  run("main(){bad(1);}", false, "Parameter error");
  run("main(){next();}", false, "Parameter error");
  {
    // GetString(): only for strings, cut to the buffer
    char text[8];
    load("main(){print(\"str\");}");
    assert(interpreter.GetString(13, text, sizeof(text)) == 3 && std::string(text) == "str"); // offset of the quote
    assert(interpreter.GetString(0, text, sizeof(text)) == -1 && interpreter.GetString(-1, text, sizeof(text)) == -1);
    assert(interpreter.GetString(100000, text, sizeof(text)) == -1 && interpreter.GetString(13, text, 0) == -1);
    assert(interpreter.GetString(13, text, 1) == 3 && text[0] == '\0'); // whole length, nothing fits
    assert(interpreter.GetString(13, text, 3) == 3 && std::string(text) == "st");
  }
  interpreter.SetHostFunctions(HOST_TEST, 3, (void*)&HostSum);
  std::cout << "Interpreter function tests passed\n";

  // Compile errors are found before anything runs
  err("main(){x=1;}", "Not a variable", 1, "main(){x=");
  err("main()\n{\n  f();\n}", "Function undefined", 3, "f(");
  err("int f(int a){return a;}\nmain(){print(f());}", "Parameter error", 2, "main(){print(f())");
  err("int f(int a){return a;}\nmain(){print(f(1,2));}", "Parameter error", 2, "main(){print(f(1,2))");
  err("void f(){}\nmain(){print(f());}", "Void value used", 2, "main(){print(f())");
  err("void f(){}\nmain(){int a=f();}", "Void value used", 2, "main(){int a=f();");
  err("void f(){}\nmain(){int a=f()+1;}", "Void value used", 2, "main(){int a=f()+");
  err("main(){print(print(1));}", "Void value used", 1, "main(){print(print(1))");
  run("main(){print((print(\"a\"), 1), 2);}", true, "a12"); // A void value is fine as the left operand of a comma
  run("int f(){print(\"b\");return 3;}main(){println(\"a\", f(), fp1(f()));}", true, "bba30.3\n"); // Calls inside the arguments print first
  err("void f(){}\nmain(){putch(f());}", "Void value used", 2, "main(){putch(f())");
  {
    // Any number of arguments up to 255
    std::string args = "1";
    for(int i = 1; i < 255; i++) args += ",1";
    run("main(){print(" + args + ");}", true, std::string(255, '1'));
    run("main(){print(" + args + ",1);}", false, "Too many arguments");
  }
  err("main(){\nbreak;}", "Break outside loop", 2, "break");
  err("main(){\ncontinue;}", "Continue outside loop", 2, "continue");
  err("main(){switch(1){case 1:continue;}}", "Continue outside loop", 1, "main(){switch(1){case 1:continue");
  err("void f(){return 1;}main(){}", "Void function returns value", 1, "void f(){return 1");
  run("main(){print(1);return 0;print(2);}", true, "1"); // main() may return a value: it is ignored
  err("main(){switch(1){case 1:case 2:case 1:break;}}", "Duplicate case", 1, "main(){switch(1){case 1:case 2:case 1:");
  err("main(){switch(1){default:default:break;}}", "Duplicate case", 1, "main(){switch(1){default:default:");
  err("main(){case 1:;}", "Case outside switch", 1, "main(){case");
  err("main(){int a;\nint a;}", "Duplicate variable name", 2, "int a");
  err("main(){int a;{int a;}int b,b;}", "Duplicate variable name", 1, "main(){int a;{int a;}int b,b");
  err("int f(int a,int a){return 1;}main(){}", "Duplicate variable name", 1, "int f(int a,int a");
  err("int a;int a;main(){}", "Duplicate variable name", 1, "int a;int a;");
  err("int f(){return 1;}int f;main(){}", "Duplicate variable name", 1, "int f(){return 1;}int f;");
  err("int f(){}\nint f(){}main(){}", "Duplicate function name", 2, "int f(");
  err("main(){}\nmain(){}", "Duplicate function name", 2, "main(");
  err("foo bar;main(){}", "Type specifier expected", 1, "foo bar");
  err("int f(a){}main(){}", "Type specifier expected", 1, "int f(a");
  err("void a;main(){}", "Type specifier expected", 1, "void a;");
  err("main(){print(1?2);}", "Colon expected", 1, "main(){print(1?2)");
  err("main(){do{}(1);}", "While expected", 1, "main(){do{}(");
  err("main(){print(1)}", "Semicolon expected", 1, "main(){print(1)}");
  err("int a=1 main(){}", "Semicolon expected", 1, "int a=1 main");
  err("main(){print((1);}", "Parentheses expected", 1, "main(){print((1);");
  err("main(){if 1;}", "Parentheses expected", 1, "main(){if 1");
  err("main(){1=2;}", "Not a variable", 1, "main(){1=");
  err("main(){int a;a+1=2;}", "Not a variable", 1, "main(){int a;a+1=");
  err("main(){int a;++5;}", "Not a variable", 1, "main(){int a;++5");
  err("main(){int a=\"x\";}", "Type mismatch", 1, "main(){int a=\"x\";");
  err("main(){\"abc\";}", "Type mismatch", 1, "main(){\"abc\";");
  err("main(){puts(1);}", "Parameter error", 1, "main(){puts(1)");
  err("main(){puts(\"a\",\"b\");}", "Parameter error", 1, "main(){puts(\"a\",\"b\");");
  run("main(){int d=0;puts(d ? \"G3\" : \"G2\");}", true, "G2\n");
  err("main(int a){}", "Parameter error", 1, "main(int a)");
  err("main(){print(1,);}", "Syntax error", 1, "main(){print(1,)");
  err("main(){int;}", "Syntax error", 1, "main(){int;");
  err("main(){print(1);", "Unbalanced braces", 1, "main(){print(1);");
  err("main(){print(1);}}", "Type specifier expected", 1, "main(){print(1);}}");
  err("main(){a.b=1;}", "Syntax error", 1, "main(){a.");
  err("main(){print(x);}\nint x;", "Not a variable", 1, "main(){print(x)"); // Globals are declared before use
  err("int g=h;int h;main(){}", "Not a variable", 1, "int g=h;");
  std::cout << "Interpreter compile error tests passed\n";

  // Runtime errors report their line
  err("int f(int n)\n{\n  return f(n + 1);\n}\nmain()\n{\n  f(0);\n}\n", "Script stack overflow", 3, "return f(n + 1)");
  err("int f()\n{\n  while(1)\n  {\n  }\n  return 1;\n}\nint g = f();\nmain()\n{\n}\n", "Script execution limit exceeded", 5, "}");
  err("main()\n{\n  fail();\n}\n", "Function failed", 3, "fail()");
  err("int a = 1 / 0;\nmain()\n{\n}\n", "Division by zero", 1, "int a = 1 / 0");
  out.limit = 3;
  err("main()\n{\n  print(\"ab\");\n  println(1, 2, 3);\n}\n", "Output aborted", 4, "println(1, 2, 3)");
  out.limit = 4096;
  // Stack: the buffer is exactly the required size and the stack is at its end,
  // so AddressSanitizer catches any push past it
  {
    // #recursion_depth N: N levels always fit, much deeper is stopped
    run("#recursion_depth 16\nint f(int n){if(n>1)return f(n-1)+1;return 1;}main(){print(f(16));}", true, "16");
    run("#recursion_depth 16\nint f(int n){if(n>1)return f(n-1)+1;return 1;}main(){print(f(320));}", false, "Script stack overflow");
    run("#recursion_depth 1000\nint f(int n){if(n>1)return f(n-1)+1;return 1;}main(){print(f(1000));}", true, "1000");
    // Without it there is no reserve: deep recursion stops
    run("int f(int n){if(n>1)return f(n-1)+1;return 1;}main(){print(f(100));}", false, "Script stack overflow");
    run("int f(){return f()+1;}main(){f();}", false, "Script stack overflow");
    // main() may call itself, like in C
    run("#recursion_depth 5\nint n=0;main(){n++;if(n<5)main();print(n);}", true, "55555");
    run("main(){main();}", false, "Script stack overflow");
    // Recursion in a global initializer
    run("int f(int n){return f(n+1);}int g=f(0);main(){}", false, "Script stack overflow");
    // Mutual recursion, with print() arguments and locals on the stack
    run("#recursion_depth 50\nint f(int n){int a=n,b=n,c=n;print(a,b,c,g(a+b+c));return 0;}int g(int n){int x=n;return f(x)+x;}main(){f(1);}", false, "Script stack overflow");
    // A non-recursive chain of many functions, every frame with locals,
    // temporaries and print() arguments: the sum of the frames fits
    std::string chain = "int f0(int a){int x=a*2,y=x+1;print(x,y,a);return (x+(y*(a+(x-(y/(a*a+1))))));}";
    int n = 48;
    for(int i = 1; i < n; i++) chain += "int f" + std::to_string(i) + "(int a){int b=a+1,c=b*2;return (b+(c*(1+f" + std::to_string(i - 1) + "(a+(b-c)))));}";
    if(!load(chain + "main(){print(f" + std::to_string(n - 1) + "(1));}") || !interpreter.Execute()) fail(chain, out.text);
    // The reserve is the depth times the largest frame
    assert(load("int f(int n){return n?f(n-1):0;}main(){print(f(1));}"));
    int plain = size;
    assert(load("#recursion_depth 0\nint f(int n){return n?f(n-1):0;}main(){print(f(1));}") && size == plain);
    assert(load("#recursion_depth 10\nint f(int n){return n?f(n-1):0;}main(){print(f(1));}"));
    assert(plain < 120 && size >= plain + 10 * 3 * 4);
  }
  // Directives
  {
    // Anywhere at the top level, with blanks and comments around
    run("int a=1;\n  #recursion_depth 3 // reserve\nint f(int n){return n?f(n-1)+1:0;}\n\t#private\nint b=2;main(){print(f(3),a,b);}", true, "312");
    run("#private\n#recursion_depth 0\nmain(){print(1);}", true, "1");
    run("main(){print(1);}\n#private", true, "1");
    run("#recursion_depth 0x10\nint f(int n){return n?f(n-1)+1:0;}main(){print(f(16));}", true, "16");
    // Errors with their lines
    // Repeated: the first #private and the largest depth count
    assert(load("int a;\n#private\nint b;\n#private\nint c;\nmain(){}") && interpreter.GetGlobalVariablesCnt() == 1);
    run("#recursion_depth 20\n#recursion_depth 2\nint f(int n){return n?f(n-1)+1:0;}main(){print(f(20));}", true, "20");
    err("#define X 1\nmain(){}", "Unknown directive", 1, "#define");
    err("#Private\nmain(){}", "Unknown directive", 1, "#Private");
    err("# 5\nmain(){}", "Unknown directive", 1, "# 5");
    err("#recursion_depth\nmain(){}", "Bad recursion depth(0...1000)", 1, "#recursion_depth");
    err("#recursion_depth 1001\nmain(){}", "Bad recursion depth(0...1000)", 1, "#recursion_depth");
    err("#recursion_depth -1\nmain(){}", "Bad recursion depth(0...1000)", 1, "#recursion_depth");
    err("#recursion_depth 99999999999\nmain(){}", "Number too big", 1, "#recursion_depth 99999999999");
    err("#private int a;\nmain(){}", "Directive not on its own line", 1, "#private");
    err("#recursion_depth 2 3\nmain(){}", "Directive not on its own line", 1, "#recursion_depth 2");
    err("int a; #private\nmain(){}", "Directive not on its own line", 1, "int a; #");
    err("main()\n{\n#private\n}", "Directive inside a function", 3, "#");
    err("main()\n{\n  print(1 # 2);\n}", "Directive not on its own line", 3, "print(1 #");
    // #private: globals below it are hidden from the host but work as usual
    assert(load("int a = 1; // A\nchar b = 'B';\n#private\nint c = a + b;\nint d;\nmain(){d++;print(a, b, c, d);}"));
    assert(interpreter.GetGlobalVariablesCnt() == 2);
    char name[8];
    int v = 0;
    const char* comment = nullptr;
    assert(interpreter.GetGlobalVariableName(1, name, sizeof(name)) && std::string(name) == "b");
    assert(!interpreter.GetGlobalVariableName(2, name, sizeof(name)));
    assert(!interpreter.GetGlobalVariableValue(2, v) && !interpreter.SetGlobalVariableValue(2, 5));
    assert(!interpreter.ResetGlobalVariableValue(2) && !interpreter.GetGlobalVariableCommentPtr(2, comment));
    assert(interpreter.GetGlobalVariableCommentPtr(0, comment));
    // Private globals are initialized again before every run, with the
    // parameters as they are now; public ones keep their values
    assert(interpreter.SetGlobalVariableValue(0, 10) && interpreter.Execute() && out.text == "10B761");
    out.text.clear();
    assert(interpreter.Execute() && out.text == "10B761");
    // Their initializers are part of the run: output, errors with their line
    assert(load("int n = 2;\n#private\nint p = f(n);\nint f(int k)\n{\n  print(\"[\", k, \"]\");\n  return 10 / k;\n}\nmain(){print(p);}"));
    assert(out.text == "[2]");
    out.text.clear();
    assert(interpreter.Execute() && out.text == "[2]5");
    out.text.clear();
    assert(interpreter.SetGlobalVariableValue(0, 0) && !interpreter.Execute());
    assert(error() == "Division by zero" && interpreter.GetErrorLine() == 7 && out.text == "[0]");
    // In slices too
    assert(interpreter.SetGlobalVariableValue(0, 5));
    out.text.clear();
    bool ok = interpreter.Execute(1u);
    while(ok && interpreter.IsRunning()) ok = interpreter.Continue(1u);
    assert(ok && out.text == "[5]2");
    // All public without it, none with it first
    assert(load("int a;int b;main(){}") && interpreter.GetGlobalVariablesCnt() == 2);
    assert(load("#private\nint a;int b;main(){}") && interpreter.GetGlobalVariablesCnt() == 0);
    assert(!interpreter.GetGlobalVariableValue(0, v));
    release();
  }
  std::cout << "Interpreter directive tests passed\n";
  // Math built-ins against long double over the whole int range: every result
  // is the exact one rounded, within a hair of 0.5(the inputs of a tie are
  // rounded too); out of range only when the exact result is
  {
    assert(load("int f, r, a, b, c;\nmain(){if(f==0)r=sinr(a,b);if(f==1)r=cosr(a,b);if(f==2)r=atan2(a,b);if(f==3)r=hypot(a,b);if(f==4)r=muldiv(a,b,c);}"));
    std::mt19937_64 g(7);
    auto any = [&]() { int bits = 2 + (int)(g() % 31); return (int)((int64_t)(g() >> (64 - bits)) - ((int64_t)1 << (bits - 1))); };
    const long double PI = 3.141592653589793238462643383279502884L;
    long double worst[5] = {0, 0, 0, 0, 0};
    for(int i = 0; i < 50000; i++) {
      int f = i % 5, a = any(), b = any(), c = any();
      if((f == 4) && (c == 0)) c = 1;
      assert(interpreter.SetGlobalVariableValue(0, f) && interpreter.SetGlobalVariableValue(2, a));
      assert(interpreter.SetGlobalVariableValue(3, b) && interpreter.SetGlobalVariableValue(4, c));
      bool ok = interpreter.Execute();
      int r = 0;
      assert(interpreter.GetGlobalVariableValue(1, r));
      long double exact = 0;
      if(f == 0) exact = a * sinl(b / 1000.0L * PI / 180.0L);
      if(f == 1) exact = a * cosl(b / 1000.0L * PI / 180.0L);
      if((f == 2) && ((a != 0) || (b != 0))) exact = atan2l(a, b) * 180000.0L / PI;
      if(f == 3) exact = sqrtl((long double)a * a + (long double)b * b);
      if(f == 4) exact = (long double)a * b / c;
      bool fits = (roundl(exact) >= INT32_MIN) && (roundl(exact) <= INT32_MAX);
      assert(ok == fits || (fabsl(exact) > 2147483647.0L));
      if(!ok) continue;
      long double e = fabsl(r - exact);
      if((f == 2) && (e > 180000)) e = fabsl(e - 360000); // -180 degrees is 180
      if(e > worst[f]) worst[f] = e;
    }
    for(long double e : worst) assert(e < 0.502L);
    release();
  }
  std::cout << "Interpreter math tests passed\n";
  // Compile nesting is limited: the compiler recurses over it
  {
    std::string deep(LITTLEC_NEST_DEPTH_MAX, '(');
    run("main(){print(" + deep + "1" + std::string(LITTLEC_NEST_DEPTH_MAX, ')') + ");}", false, "Nesting is too deep");
    std::string ok(LITTLEC_NEST_DEPTH_MAX / 2 - 3, '(');
    run("main(){print(" + ok + "1" + std::string(ok.size(), ')') + ");}", true, "1");
    std::string blocks;
    for(int i = 0; i < LITTLEC_NEST_DEPTH_MAX + 2; i++) blocks += "{"; // The body and one statement too many
    run("main()" + blocks + std::string(LITTLEC_NEST_DEPTH_MAX + 2, '}'), false, "Nesting is too deep");
    run("main()" + blocks.substr(1) + std::string(LITTLEC_NEST_DEPTH_MAX + 1, '}'), true, "");
    std::string minus;
    for(int i = 0; i < LITTLEC_NEST_DEPTH_MAX + 1; i++) minus += "- ";
    run("main(){print(" + minus + "1);}", false, "Nesting is too deep");
  }
  std::cout << "Interpreter runtime error and limit tests passed\n";

  // Buffer: CalculateRequiredSize() is exactly what Compile() uses
  {
    std::string source = "int a=1,b=2;char c='x';int f(int n){return n*a;}main(){int i;for(i=0;i<3;i++)print(f(i),c,\" \");}";
    program.assign(source.begin(), source.end()); program.push_back(0);
    interpreter.SetPgmBuffer(program.data(), program.size());
    // Compile() without CalculateRequiredSize() counts by itself: a fixed
    // buffer that is big enough works, one too small is refused
    std::vector<uint32_t> first(64);
    assert(interpreter.Compile(first.data(), 256));
    out.text.clear();
    assert(interpreter.Execute() && out.text == "0x 1x 2x ");
    interpreter.SetPgmBuffer(program.data(), program.size());
    assert(!interpreter.Compile(first.data(), 16) && error() == "Buffer too small");
    // Errors of both passes are found the same way, with their position
    for(std::string bad : {"main(){x}", "main(){x;}"}) {
      std::vector<char> text(bad.begin(), bad.end());
      text.push_back(0);
      interpreter.SetPgmBuffer(text.data(), text.size());
      assert(!interpreter.Compile(first.data(), 256) && interpreter.GetErrorLine() == 1);
      assert(error() == ((bad == "main(){x}") ? "Semicolon expected" : "Not a variable"));
    }
    interpreter.SetPgmBuffer(program.data(), program.size());
    int need = interpreter.CalculateRequiredSize();
    assert(need > 0 && need <= 256);
    std::vector<uint32_t> big(need / 4 + 2);
    assert(!interpreter.Compile(big.data(), need - 1) && error() == "Buffer too small" && interpreter.GetErrorLinePtr() == nullptr);
    assert(!interpreter.Compile((char*)big.data() + 1, need) && error() == "Buffer not aligned");
    assert(!interpreter.Compile(nullptr, need) && error() == "Buffer too small");
    assert(!interpreter.Execute() && error() == "Program not compiled");
    // Twice the same size, and the bytes past it untouched
    memset(big.data(), 0xA5, big.size() * 4);
    assert(interpreter.CalculateRequiredSize() == need);
    assert(interpreter.Compile(big.data(), need));
    for(size_t i = need; i < big.size() * 4; i++) assert(((uint8_t*)big.data())[i] == 0xA5);
    out.text.clear();
    assert(interpreter.Execute() && out.text == "0x 1x 2x ");
    // A program changed between CalculateRequiredSize() and Compile() is an error, not a write past the buffer
    program[source.find("main")] = 'x';
    for(char& ch : program) if(ch == 'i') ch = 'j';
    source = std::string(program.data());
    source.replace(source.find("n*a"), 3, "n*a+n*a+n*a");
    program.assign(source.begin(), source.end()); program.push_back(0);
    assert(!interpreter.Compile(big.data(), need));
    for(size_t i = need; i < big.size() * 4; i++) assert(((uint8_t*)big.data())[i] == 0xA5);
  }
  // Text changed between CalculateRequiredSize() and Compile(): an error, nothing written past the buffer
  {
    std::string s = "main(){print(1);}  ";
    std::vector<char> text(s.begin(), s.end());
    text.push_back(0);
    interpreter.SetPgmBuffer(text.data(), (int)text.size());
    int need = interpreter.CalculateRequiredSize();
    assert(need > 0);
    std::vector<uint32_t> big(need / 4 + 4, 0xA5A5A5A5u);
    memcpy(text.data(), "main(){print(999);}", 19); // same length, a bigger constant needs a bigger instruction
    assert(!interpreter.Compile(big.data(), need) && error() == "Program text changed" && interpreter.GetErrorLinePtr() == nullptr);
    for(size_t i = need; i < big.size() * 4; i++) assert(((uint8_t*)big.data())[i] == 0xA5);
  }
  // Limits: each with its own message
  {
    // 256 globals, functions; 254 locals with the 2 slots of the frame header
    std::string g, f, l;
    for(int i = 0; i < 256; i++) g += "int g" + std::to_string(i) + ";\n";
    run(g + "main(){}", true, "");
    err(g + "int x;\nmain(){}", "Too many globals", 257, "int x;");
    for(int i = 0; i < 255; i++) f += "int f" + std::to_string(i) + "(){return 0;}\n";
    run(f + "main(){}", true, "");
    err(f + "int x(){return 0;}\nmain(){}", "Too many functions", 257, "main("); // main() is the 257th
    for(int i = 0; i < 254; i++) l += "int a" + std::to_string(i) + ";";
    run("main(){" + l + "}", true, "");
    err("main(){" + l + "\nint x;}", "Too many locals", 2, "int x");
    // A parameter takes a slot too
    run("int f(int p){" + l.substr(0, l.rfind("int a253;")) + "return p;}main(){print(f(7));}", true, "7");
    run("int f(int p){" + l + "return p;}main(){}", false, "Too many locals");
    // Program text and bytecode limits of 16 bit addresses
    if(sizeof(LITTLEC_ADDR_TYPE) == 2) {
      run("main(){}//" + std::string(70000, 'x'), false, "Program listing too big");
      assert(interpreter.GetErrorLinePtr() == nullptr);
      std::string args = "1";
      for(int i = 1; i < 200; i++) args += ",1";
      std::string body;
      for(int i = 0; i < 90; i++) body += "print(" + args + ");\n";
      // A print() of 200 arguments is 803 bytes of bytecode: the 82nd(line 83) doesn't fit
      run("main(){\n" + body + "}", false, "Compiled program too big");
      assert(interpreter.GetErrorLine() == 83);
    }
    // Host functions: 256 can be called, the 257th can't
    std::vector<std::string> names;
    std::vector<LittleC::HostFunctionDesc> table;
    for(int i = 0; i < 257; i++) names.push_back("h" + std::to_string(i));
    for(int i = 0; i < 257; i++) table.push_back({names[i].c_str(), HostTwice, 1});
    interpreter.SetHostFunctions(table.data(), (int)table.size(), nullptr);
    run("main(){print(h255(4));}", true, "8");
    err("main(){\nprint(h256(4));}", "Too many host functions", 2, "print(h256(4))");
    interpreter.SetHostFunctions(HOST_TEST, 3, (void*)&HostSum);
  }
  // Calls out of order fail with an error
  {
    LittleC fresh;
    assert(!fresh.Execute() && fresh.GetErrorText() != nullptr);
    assert(!fresh.Compile(nullptr, 0) && fresh.GetErrorText() != nullptr);
    assert(fresh.CalculateRequiredSize() == 0 && std::string(fresh.GetErrorText()) == "main() not found");
    assert(!fresh.ResetGlobalVariableValue(0) && fresh.GetGlobalVariablesCnt() == 0);
    int v = 0;
    const char* ptr = nullptr;
    char name[8];
    assert(!fresh.GetGlobalVariableValue(0, v) && !fresh.SetGlobalVariableValue(0, v));
    assert(!fresh.GetGlobalVariableName(0, name, sizeof(name)) && !fresh.GetGlobalVariableCommentPtr(0, ptr));
  }
  // Errors are cleared by every call that can report one
  {
    auto broken = [&]() { assert(!load("main(){print(1/0);}") || !interpreter.Execute()); assert(interpreter.GetErrorText() != nullptr); };
    broken();
    program.assign({'m','a','i','n','(',')','{','}',0});
    interpreter.SetPgmBuffer(program.data(), program.size());
    assert(interpreter.GetErrorText() == nullptr && interpreter.GetErrorLinePtr() == nullptr && interpreter.GetErrorLine() == 0);
    broken();
    assert(load("main(){}") && interpreter.GetErrorText() == nullptr); // CalculateRequiredSize(), Compile()
    broken();
    assert(load("int a=1;main(){print(1);}"));
    assert(!interpreter.Compile(buf, size - 1) && interpreter.GetErrorText() != nullptr);
    assert(interpreter.Compile(buf, size) && interpreter.GetErrorText() == nullptr); // Compile()
    assert(!interpreter.Compile(buf, size - 1));
    assert(interpreter.CalculateRequiredSize() == size && interpreter.GetErrorText() == nullptr); // CalculateRequiredSize()
    assert(interpreter.Compile(buf, size));
    load("int z=0;int a=1/z;main(){print(1/z);}");
    assert(error() == "Division by zero");
    load("int z=1;int a=1/z;main(){print(1/z);}");
    assert(interpreter.SetGlobalVariableValue(0, 0));
    assert(!interpreter.Execute() && error() == "Division by zero");
    assert(interpreter.SetGlobalVariableValue(0, 1));
    assert(interpreter.ResetGlobalVariableValue(1) && interpreter.GetErrorText() == nullptr); // ResetGlobalVariableValue()
    assert(interpreter.SetGlobalVariableValue(0, 0));
    assert(!interpreter.Execute());
    assert(interpreter.SetGlobalVariableValue(0, 1));
    assert(interpreter.Execute() && interpreter.GetErrorText() == nullptr); // Execute()
  }
  // Globals: parameters in declaration order, initializers, reset, comments
  {
    std::string source =
      "int a = 5;    //   Label A; 1000; mm\n"
      "int b = f(a), c = g; // shared\n"
      "char d = 'q';\n"
      "int g;\n"
      "int e = \"//\" ? 1 : 2; // after a string\n"
      "int h = 7 /* // */ ; // after a comment\n"
      "int f(int x) { return x * 2 + c; }\n"
      "main() { a = 100; b = 0; print(a, b, d); }\n";
    // A string isn't a condition: found by CalculateRequiredSize()
    assert(!load(source) && error() == "Type mismatch" && interpreter.GetErrorLine() == 5);
    source.replace(source.find("int e = \"//\" ? 1 : 2"), 20, "int e = 2           ");
    // g is used before its declaration: found by Compile()
    assert(!load(source) && error() == "Not a variable" && interpreter.GetErrorLine() == 2);
    source.replace(source.find("c = g"), 5, "c = 3");
    assert(load(source));
    assert(interpreter.GetGlobalVariablesCnt() == 7);
    const char* names[] = {"a", "b", "c", "d", "g", "e", "h"};
    int values[] = {5, 10, 3, 'q', 0, 2, 7};
    for(int i = 0; i < 7; i++) {
      char name[16];
      int v = -1;
      assert(interpreter.GetGlobalVariableName(i, name, sizeof(name)) && std::string(name) == names[i]);
      assert(interpreter.GetGlobalVariableValue(i, v) && v == values[i]);
    }
    char small[3];
    assert(interpreter.GetGlobalVariableName(0, small, 1) && small[0] == '\0');
    assert(!interpreter.GetGlobalVariableName(7, small, sizeof(small)) && !interpreter.GetGlobalVariableName(-1, small, sizeof(small)));
    auto comment = [&](int i) {
      const char* ptr = nullptr;
      if(!interpreter.GetGlobalVariableCommentPtr(i, ptr)) return std::string("<none>");
      const char* end = ptr;
      while(*end != '\n' && *end != '\0') end++;
      return std::string(ptr, end);
    };
    assert(comment(0) == "Label A; 1000; mm");
    assert(comment(1) == "shared" && comment(2) == "shared");
    assert(comment(3) == "<none>" && comment(4) == "<none>");
    assert(comment(5) == "after a string" && comment(6) == "after a comment");
    // main() changes globals: they keep the values, reset runs the initializer again
    out.text.clear();
    assert(interpreter.Execute() && out.text == "1000q");
    int v = 0;
    assert(interpreter.GetGlobalVariableValue(0, v) && v == 100);
    assert(interpreter.ResetGlobalVariableValue(1)); // f(a) with a = 100
    assert(interpreter.GetGlobalVariableValue(1, v) && v == 203);
    assert(interpreter.ResetGlobalVariableValue(0) && interpreter.GetGlobalVariableValue(0, v) && v == 5);
    assert(interpreter.SetGlobalVariableValue(3, 300) && interpreter.GetGlobalVariableValue(3, v) && v == 44); // char
    assert(!interpreter.SetGlobalVariableValue(7, 1) && !interpreter.ResetGlobalVariableValue(7));
    // Globals with an initializer calling a later function
    run("int a = f(3);int f(int x){return x*x;}main(){print(a);}", true, "9");
    run("int a = GetNothing();main(){}", false, "Function undefined");
  }
  // Text: up to size or a null character; blank or empty programs
  {
    std::string source = "main(){print(1);}";
    program.assign(source.begin(), source.end());
    program.push_back('X');
    interpreter.SetPgmBuffer(program.data(), (int)source.size());
    assert(interpreter.CalculateRequiredSize() > 0);
    program.assign({'m','a','i','n','(',')','{','}',0,'x','x'});
    interpreter.SetPgmBuffer(program.data(), program.size());
    assert(interpreter.CalculateRequiredSize() > 0);
    run("", false, "main() not found");
    run("  \n\t ", false, "main() not found");
    interpreter.SetPgmBuffer(nullptr, 0);
    assert(interpreter.CalculateRequiredSize() == 0);
  }
  release();
  if(failures != 0) std::abort();
  // Slices
  {
    const std::string source = "int n=3;int f(int a,int b){int s=0;for(int i=0;i<a;i++)s+=b;return s;}main(){for(int k=0;k<300;k++)print(f(k,n),\" \");}";
    assert(load(source) && interpreter.Execute(0u) && !interpreter.IsRunning());
    const std::string whole = out.text;
    // Nothing paused
    assert(!interpreter.Continue() && error() == "Program not running");
    // A clock: every read is one tick later, and it wraps around
    static uint32_t ticks;
    struct Clock { static uint32_t Get() { ticks++; return ticks; } };
    interpreter.SetClock(Clock::Get);
    for(uint32_t slice : {1u, 2u, 5u, 50u}) {
      ticks = 0xFFFFFFF0u;
      out.text.clear();
      int pauses = 0;
      bool ok = interpreter.Execute(slice);
      while(ok && interpreter.IsRunning()) { pauses++; ok = interpreter.Continue(slice); }
      assert(ok && out.text == whole && pauses > 0);
    }
    // Slice 0 with a clock: no limit, the clock is never read
    ticks = 0u;
    out.text.clear();
    assert(interpreter.Execute() && !interpreter.IsRunning() && out.text == whole && ticks == 0u);
    interpreter.SetClock(nullptr);
    // Every call that runs code, compiles or sets the program ends a paused run
    auto paused = [&]() { out.text.clear(); assert(interpreter.Execute(1u) && interpreter.IsRunning()); };
    paused();
    assert(interpreter.ResetGlobalVariableValue(0) && !interpreter.IsRunning() && !interpreter.Continue());
    paused();
    assert(interpreter.Compile(buf, size) && !interpreter.IsRunning() && !interpreter.Continue());
    paused();
    assert(interpreter.Execute() && out.text == whole);
    paused();
    assert(interpreter.CalculateRequiredSize() == size && !interpreter.IsRunning() && !interpreter.Continue());
    assert(interpreter.Compile(buf, size));
    paused();
    interpreter.SetPgmBuffer(program.data(), program.size());
    assert(!interpreter.IsRunning() && !interpreter.Continue() && error() == "Program not running");
    // Globals can be read and set while paused, the run goes on with them
    assert(interpreter.CalculateRequiredSize() == size && interpreter.Compile(buf, size));
    paused();
    assert(interpreter.SetGlobalVariableValue(0, 1));
    while(interpreter.IsRunning()) assert(interpreter.Continue(1000u));
    assert(out.text != whole && out.text.substr(0, 2) == "0 ");
    release();
  }
  std::cout << "Interpreter slice tests passed\n";
  std::cout << "Interpreter memory, globals and API tests passed\n";
}

// Interpreter fuzzing: the bundled scripts with characters and tokens deleted,
// duplicated, swapped and inserted, and random token soup. Every input must
// end in output or an error: no crash, no sanitizer report, no hang, and the
// error position inside the text. LITTLEC_FUZZ_SEED and LITTLEC_FUZZ_COUNT
// set the seed and the number of cases, SCRIPTS_DIR where the scripts are.
static bool HostPos(void*, const int*, int, int& ret) { ret = 12345; return true; }
static const LittleC::HostFunctionDesc HOST_FUZZ[] = {
  {"GetAxisPosX", HostPos}, {"GetAxisPosY", HostPos}, {"GetAxisPosZ", HostPos},
  {"GetMetricAxisPosX", HostPos}, {"GetMetricAxisPosY", HostPos}, {"GetMetricAxisPosZ", HostPos},
  {"GetImperialAxisPosX", HostPos}, {"GetImperialAxisPosY", HostPos}, {"GetImperialAxisPosZ", HostPos},
  {"IsLatheDiameterMode", HostPos}, {"twice", HostTwice, 1}, {"fail", HostFail},
  {"log", HostLog, LittleC::ANY_ARGS, LittleC::ARGS_TYPED}, {"len", HostLen, 1, LittleC::ARGS_STRING},
  {"note", HostVoid, 1, LittleC::ARGS_VALUES, LittleC::T_VOID}};
static std::string fuzz_case;
static void FuzzAlarm(int) {
  static const char msg[] = "Interpreter fuzz case hangs, its text is in fuzz_hang.c\n";
  FILE* f = fopen("fuzz_hang.c", "w");
  if(f) { fwrite(fuzz_case.data(), 1, fuzz_case.size(), f); fclose(f); }
  (void)!write(2, msg, sizeof(msg) - 1);
  std::abort();
}

void interpreter_fuzz() {
  const char* dir = getenv("SCRIPTS_DIR");
  uint32_t seed = getenv("LITTLEC_FUZZ_SEED") ? (uint32_t)strtoul(getenv("LITTLEC_FUZZ_SEED"), nullptr, 10) : 1u;
  int count = getenv("LITTLEC_FUZZ_COUNT") ? atoi(getenv("LITTLEC_FUZZ_COUNT")) : 3000;
  std::vector<std::string> sources;
  for(const char* name : {"Drilling.ms", "Enlarging.ms", "Facing.ls", "Facing.ms", "Grooving.ls", "ThreadMilling.ms", "Threading.ls", "Turning.ls"}) {
    std::string path = std::string(dir ? dir : "Scripts") + "/" + name;
    FILE* f = fopen(path.c_str(), "rb");
    if(!f) continue;
    std::string text;
    char chunk[4096];
    size_t n;
    while((n = fread(chunk, 1, sizeof(chunk), f)) > 0) text.append(chunk, n);
    fclose(f);
    sources.push_back(text);
  }
  assert(!sources.empty());
  // Directives and recursion, which the bundled scripts don't have
  sources.push_back("#recursion_depth 20\nint n = 5; // N\n#private\nint calls;\n"
                    "int fact(int k)\n{\n  calls++;\n  return (k < 2) ? 1 : k * fact(k - 1);\n}\n"
                    "main()\n{\n  for(int i = 1; i <= n; i++) println(i, \" \", fact(i), \" \", calls);\n}\n");
  static const char* const VOCABULARY[] = {
    "int", "char", "void", "if", "else", "for", "do", "while", "switch", "case", "default", "return", "continue", "break",
    "main", "f", "g", "x", "y", "print", "println", "puts", "putch", "abs", "sqrt", "muldiv", "hypot", "sinr", "cosr", "atan2", "min", "max", "clamp", "fp3", "fp9", "twice", "fail", "GetMetricAxisPosX",
    "0", "1", "-1", "7", "255", "2147483647", "0x7FFFFFFF", "'a'", "'\\n'", "\"s\"", "\"a\\tb\"",
    "+", "-", "*", "/", "%", "=", "+=", "-=", "*=", "/=", "%=", "++", "--", "==", "!=", "<", "<=", ">", ">=", "&&", "||", "!",
    "?", ":", ",", "(", ")", "{", "}", ";", "&", "|", "~", "<<", "\\", "\"", "'", "/*", "*/", "//", "\n", " ",
    "#", "\n#private\n", "\n#recursion_depth 3\n", "private", "recursion_depth", "1000", "1001"};
  const int words = sizeof(VOCABULARY) / sizeof(VOCABULARY[0]);
  std::mt19937 rnd(seed);
  auto pick = [&](size_t n) { return n == 0 ? (size_t)0 : (size_t)(rnd() % n); };
  // Tokens of a text, roughly: names, numbers, everything else one character
  auto tokens = [](const std::string& s) {
    std::vector<std::pair<size_t, size_t>> list;
    for(size_t i = 0; i < s.size();) {
      size_t j = i + 1;
      if(isalnum((unsigned char)s[i]) || s[i] == '_') while(j < s.size() && (isalnum((unsigned char)s[j]) || s[j] == '_')) j++;
      if(!isspace((unsigned char)s[i])) list.emplace_back(i, j - i);
      i = j;
    }
    return list;
  };
  signal(SIGALRM, FuzzAlarm);
  LittleC interpreter;
  Output out;
  out.limit = 1 << 16;
  interpreter.SetOutput(Output::Append, &out);
  interpreter.SetHostFunctions(HOST_FUZZ, sizeof(HOST_FUZZ) / sizeof(HOST_FUZZ[0]), &interpreter);
  int compiled = 0, executed = 0;
  for(int n = 0; n < count; n++) {
    std::string s;
    if(rnd() % 8 == 0) {
      // Random token soup, sometimes inside a main()
      int len = 1 + (int)pick(60);
      for(int i = 0; i < len; i++) { s += VOCABULARY[pick(words)]; s += (rnd() % 3) ? " " : ""; }
      if(rnd() % 2) s = "main(){" + s + "}";
    } else {
      s = sources[pick(sources.size())];
      int edits = 1 + (int)pick(6);
      for(int e = 0; e < edits && !s.empty(); e++) {
        auto list = tokens(s);
        size_t a = pick(s.size()), len = 1 + pick(10);
        if(a + len > s.size()) len = s.size() - a;
        switch(rnd() % 8) {
          case 0: s.erase(a, len); break;                                     // delete characters
          case 1: s.insert(a, s.substr(a, len)); break;                       // duplicate characters
          case 2: s.insert(pick(s.size()), VOCABULARY[pick(words)]); break;   // insert a token
          case 3: s[a] = (char)(32 + pick(95)); break;                        // change a character
          default: {
            if(list.size() < 2) break;
            auto x = list[pick(list.size())], y = list[pick(list.size())];
            if(x.first > y.first) std::swap(x, y);
            int kind = rnd() % 3;
            if(kind == 0) s.erase(x.first, x.second);                         // delete a token
            else if(kind == 1) s.insert(x.first, s.substr(y.first, y.second) + " "); // copy a token
            else if(x.first + x.second <= y.first) {                         // swap two tokens
              std::string tx = s.substr(x.first, x.second), ty = s.substr(y.first, y.second);
              s.replace(y.first, y.second, tx);
              s.replace(x.first, x.second, ty);
            }
          }
        }
      }
    }
    fuzz_case = s;
    alarm(10);
    std::vector<char> text(s.begin(), s.end());
    text.push_back('\0');
    interpreter.SetPgmBuffer(text.data(), (int)text.size());
    auto check_error = [&](bool ok) {
      if(ok) { assert(interpreter.GetErrorText() == nullptr); return; }
      assert(interpreter.GetErrorText() != nullptr);
      const char* p = interpreter.GetErrorLinePtr();
      if(p != nullptr) {
        assert(p >= text.data() && interpreter.GetErrorLineLen() >= 0 && p + interpreter.GetErrorLineLen() <= text.data() + s.size());
        assert(interpreter.GetErrorLine() >= 1);
      }
    };
    int size = interpreter.CalculateRequiredSize();
    bool ok = (size != 0);
    check_error(ok);
    if(ok) {
      void* buf = ::operator new(size);
      ok = interpreter.Compile(buf, size);
      check_error(ok);
      if(ok) {
        compiled++;
        int globals = interpreter.GetGlobalVariablesCnt();
        for(int i = 0; i < globals; i++) {
          char name[32];
          const char* comment = nullptr;
          int v = 0;
          assert(interpreter.GetGlobalVariableName(i, name, sizeof(name)) && interpreter.GetGlobalVariableValue(i, v));
          if(interpreter.GetGlobalVariableCommentPtr(i, comment)) assert(comment >= text.data() && comment <= text.data() + s.size());
          if(rnd() % 2) interpreter.SetGlobalVariableValue(i, (int)rnd());
        }
        // Run in slices of random size, up to about 4,000,000 instructions, then the
        // run is abandoned paused
        auto sliced = [&]() {
          uint32_t slice = 1u + (uint32_t)pick(5000);
          bool done = interpreter.Execute(slice);
          for(uint32_t used = slice; done && interpreter.IsRunning() && (used < 4000000u); used += slice) done = interpreter.Continue(slice);
          check_error(done);
          return done;
        };
        out.text.clear();
        ok = sliced();
        if(ok) executed++;
        if(globals > 0) {
          // Ends a paused run
          check_error(interpreter.ResetGlobalVariableValue((int)pick(globals)));
          assert(!interpreter.IsRunning());
        }
        out.text.clear();
        if(sliced() && interpreter.IsRunning() && rnd() % 2) {
          // Unsliced Execute() ends the paused run and starts a new one: give
          // it no time, a slice of 1 pauses at once or ends
          assert(interpreter.Execute(1u) || interpreter.GetErrorText() != nullptr);
        }
      }
      // Text changed between CalculateRequiredSize() and Compile(): an error or a program,
      // never a write past the buffer
      if(!s.empty() && rnd() % 4 == 0) {
        interpreter.SetPgmBuffer(text.data(), (int)text.size());
        if(interpreter.CalculateRequiredSize() == size) {
          text[pick(s.size())] = (char)(32 + pick(95));
          check_error(interpreter.Compile(buf, size));
        }
      }
      ::operator delete(buf);
    }
    alarm(0);
  }
  std::cout << "Interpreter fuzzing passed: seed " << seed << ", " << count << " cases, " << compiled << " compiled, " << executed << " ran to the end\n";
}

// What GrblComm relies on in Decimal32: FromString() tells how many characters
// the number took, ToFixedPoint() gives exact counts.
void decimal_tests() {
  Decimal32 d(7);
  assert(d.FromString("12.700,5") == 6 && d.ToFixedPoint(1000) == 12700 && d.GetExp() == 3);
  assert(d.FromString("-1.25:1]") == 5 && d.ToFixedPoint(1000) == -1250 && d.ToFixedPoint(100) == -125);
  assert(d.FromString("  +3") == 4 && d.ToFixedPoint(10000) == 30000);
  assert(d.FromString("5.") == 2 && d.FromString(".5") == 2 && d.ToFixedPoint(1000) == 500);
  assert(d.FromString("0") == 1 && d == Decimal32(0));
  // No number: nothing taken, value stays
  d = Decimal32(7);
  for(const char* bad : {"", "-", ".", "nan", "inf", ",1", "x1"}) assert(d.FromString(bad) == 0 && d == Decimal32(7));
  assert(d.FromString(nullptr) == 0);
  // Number ends at the first character that can't belong to it
  assert(d.FromString("1e99") == 1 && d.FromString("1.2.3") == 3 && d.FromString("1-2") == 1);
  // 4.035 is the number a float turns into 4034
  assert(d.FromString("4.035") == 5 && d.ToFixedPoint(1000) == 4035);
  assert(d.FromString("2.5001") == 6 && d.ToFixedPoint(10000) == 25001);
  // Extra decimals are cut, not rounded, toward zero
  assert(d.FromString("1.2349") && d.ToFixedPoint(1000) == 1234 && d.ToFixedPoint(1) == 1);
  assert(d.FromString("-1.2349") && d.ToFixedPoint(1000) == -1234 && d.ToFixedPoint(1) == -1);
  assert(d.FromString("499.6") && d.ToFixedPoint(1) == 499);
  // Out of range result is clamped
  assert(d.FromString("268435455") && d.ToFixedPoint(1000) == INT32_MAX);
  assert(d.FromString("-268435455") && d.ToFixedPoint(1000) == INT32_MIN);
  // Machine position minus work offset is exact
  Decimal32 mpos, wco;
  mpos.FromString("113.200"); wco.FromString("100.500");
  assert((mpos - wco).ToFixedPoint(1000) == 12700);
  std::cout << "Decimal32 parsing and fixed point tests passed\n";
}

int main() { comm_tests(); status_after_cmd_tests(); probe_tests(); status_fields_tests(); host_command_tests(); tool_table_tests(); machine_move_tests(); realtime_filter_tests(); alarm_tests(); status_code_tests(); decimal_tests(); sender_tests(); line_number_tests(); tool_change_tests(); interpreter_tests(); interpreter_fuzz(); }
