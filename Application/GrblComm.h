//******************************************************************************
//  @file GrblComm.h
//  @author Nicolai Shlapunov
//
//  @details GrblComm: Grbl Communication Class, header
//
//  @copyright Copyright (c) 2023, Devtronic & Nicolai Shlapunov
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

#ifndef GrblComm_h
#define GrblComm_h

// *****************************************************************************
// ***   Includes   ************************************************************
// *****************************************************************************
#include "DevCore.h"

#include "NVM.h"

// *****************************************************************************
// ***   Debug defines   *******************************************************
// *****************************************************************************
// Mirrors the traffic to the USB CDC port. Inactive while the USB interface
// is the transport(NVM::TRANSPORT_USB), which carries the link itself on it.
//#define SEND_DATA_TO_USB

// *****************************************************************************
// ***   GrblComm Class   ******************************************************
// *****************************************************************************
class GrblComm : public AppTask
{
  public:
    // *************************************************************************
    // ***   Tx Control Enum   *************************************************
    // *************************************************************************
    typedef enum : uint8_t
    {
      CTRL_GPIO_PIN = 0u,  // Dedicated pin(open drain) is used for MPG control toggle
      CTRL_SW_COMMAND,     // CMD_MPG_MODE_TOGGLE(0x8B) is used for MPG control toggle
      CTRL_PIN_AND_SW_CMD, // Both dedicated pin and CMD_MPG_MODE_TOGGLE(0x8B) is used for MPG control toggle(for LED indication)
      CTRL_FULL,           // Full control if MPG connected to primary UART
      CTRL_TX_CNT
    } ctrl_tx_t;

    // *************************************************************************
    // ***   State Enum   ******************************************************
    // *************************************************************************
    typedef enum : uint8_t
    {
      UNKNOWN = 0,
      IDLE,
      RUN,
      JOG,
      HOLD,
      ALARM,
      CHECK,
      DOOR,
      TOOL,
      HOME,
      SLEEP,
      STATE_CNT
    } state_t;

    // *************************************************************************
    // ***   Axis Index Enum   *************************************************
    // *************************************************************************
    typedef enum
    {
       AXIS_X = 0,
       AXIS_Y = 1,
       AXIS_Z = 2,
       AXIS_A = 3,
       AXIS_B = 4,
       AXIS_C = 5,
       AXIS_CNT
    } Axis_t;

    // *************************************************************************
    // ***   Real Time Commands Enum   *****************************************
    // *************************************************************************
    enum : uint8_t
    {
      // Define realtime command special characters. These characters are 'picked-off' directly from the
      // serial read data stream and are not passed to the grbl line execution parser. Select characters
      // that do not and must not exist in the streamed g-code program. ASCII control characters may be
      // used, if they are available per user setup. Also, extended ASCII codes (>127), which are never in
      // g-code programs, maybe selected for interface programs.
      // NOTE: If changed, manually update help message in report.c.
      CMD_EXIT = 0x03,   // ctrl-C (ETX)
      CMD_REBOOT = 0x14, // ctrl-T (DC4) - only acted upon if preceded by 0x1B (ESC)
      CMD_RESET = 0x18,  // ctrl-X (CAN)
      CMD_STOP = 0x19,   // ctrl-Y (EM)
      CMD_STATUS_REPORT_LEGACY = '?',
      CMD_CYCLE_START_LEGACY = '~',
      CMD_FEED_HOLD_LEGACY = '!',
      CMD_PROGRAM_DEMARCATION = '%',

      // NOTE: All override realtime commands must be in the extended ASCII character set, starting
      // at character value 128 (0x80) and up to 255 (0xFF). If the normal set of realtime commands,
      // such as status reports, feed hold, reset, and cycle start, are moved to the extended set
      // space, protocol.c's protocol_process_realtime() will need to be modified to accommodate the change.
      CMD_STATUS_REPORT = 0x80, // TODO: use 0x05 ctrl-E ENQ instead?
      CMD_CYCLE_START = 0x81,   // TODO: use 0x06 ctrl-F ACK instead? or SYN/DC2/DC3?
      CMD_FEED_HOLD = 0x82,     // TODO: use 0x15 ctrl-U NAK instead?
      CMD_GCODE_REPORT = 0x83,
      CMD_SAFETY_DOOR = 0x84,
      CMD_JOG_CANCEL  = 0x85,
//      CMD_DEBUG_REPORT = 0x86, // Only when DEBUG enabled, sends debug report in '{}' braces.
      CMD_STATUS_REPORT_ALL = 0x87,
      CMD_OPTIONAL_STOP_TOGGLE = 0x88,
      CMD_SINGLE_BLOCK_TOGGLE = 0x89,
      CMD_OVERRIDE_FAN0_TOGGLE = 0x8A,       // Toggle Fan 0 on/off, not implemented by the core.
      CMD_MPG_MODE_TOGGLE = 0x8B,            // Toggle MPG mode on/off
      CMD_AUTO_REPORTING_TOGGLE = 0x8C,      // Toggle auto real time reporting if configured.
      CMD_OVERRIDE_FEED_RESET = 0x90,        // Restores feed override value to 100%.
      CMD_OVERRIDE_FEED_COARSE_PLUS = 0x91,
      CMD_OVERRIDE_FEED_COARSE_MINUS = 0x92,
      CMD_OVERRIDE_FEED_FINE_PLUS = 0x93,
      CMD_OVERRIDE_FEED_FINE_MINUS = 0x94,
      CMD_OVERRIDE_RAPID_RESET = 0x95,       // Restores rapid override value to 100%.
      CMD_OVERRIDE_RAPID_MEDIUM = 0x96,
      CMD_OVERRIDE_RAPID_LOW = 0x97,
//      CMD_OVERRIDE_RAPID_EXTRA_LOW = 0x98, // *NOT SUPPORTED*
      CMD_OVERRIDE_SPINDLE_RESET = 0x99,     // Restores spindle override value to 100%.
      CMD_OVERRIDE_SPINDLE_COARSE_PLUS = 0x9A,
      CMD_OVERRIDE_SPINDLE_COARSE_MINUS = 0x9B,
      CMD_OVERRIDE_SPINDLE_FINE_PLUS = 0x9C,
      CMD_OVERRIDE_SPINDLE_FINE_MINUS = 0x9D,
      CMD_OVERRIDE_SPINDLE_STOP = 0x9E,
      CMD_OVERRIDE_COOLANT_FLOOD_TOGGLE = 0xA0,
      CMD_OVERRIDE_COOLANT_MIST_TOGGLE = 0xA1,
      CMD_PID_REPORT = 0xA2,
      CMD_TOOL_ACK = 0xA3,
      CMD_PROBE_CONNECTED_TOGGLE = 0xA4,
    };

    // *************************************************************************
    // ***   Received cancel character   ***************************************
    // *************************************************************************
    // * Same value as CMD_RESET above, but the meaning depends on which way it
    // * travels. Sent TO the controller, 0x18 soft resets grblHAL. Arriving
    // * FROM it, it only says "the line you were assembling is gone" - so the
    // * receive path throws away the partial line and waits for the next
    // * terminator before parsing anything.
    // *
    // * FramedUart inserts one of these ahead of the first payload after lost
    // * frames, which is the only reason the pendant sees it in practice. Its
    // * RESYNC_MARKER has to keep this value, and the branch that handles it in
    // * PollSerial() is not dead code even though nothing here sends one.
    static const uint8_t ASCII_CAN = 0x18u;

    // *************************************************************************
    // ***   Received command lost character   *********************************
    // *************************************************************************
    // * Injected by the transport, never sent by the controller: it says the
    // * command still waiting for a response was given up on and never
    // * arrived. Handled like a failed command so a caller streaming a program
    // * stops instead of moving on - a skipped g-code line moves the machine
    // * somewhere the operator never asked for.
    // *
    // * FramedUart::CMD_LOST_MARKER has to keep this value.
    static const uint8_t ASCII_NAK = 0x15u;

    // *************************************************************************
    // ***   Alarm executor codes. Zero is reserved.   *************************
    // *************************************************************************
    typedef enum : uint8_t
    {
      Alarm_None = 0,                             //!< 0
      Alarm_HardLimit = 1,                        //!< 1
      Alarm_SoftLimit = 2,                        //!< 2
      Alarm_AbortCycle = 3,                       //!< 3
      Alarm_ProbeFailInitial = 4,                 //!< 4
      Alarm_ProbeFailContact = 5,                 //!< 5
      Alarm_HomingFailReset = 6,                  //!< 6
      Alarm_HomingFailDoor = 7,                   //!< 7
      Alarm_FailPulloff = 8,                      //!< 8
      Alarm_HomingFailApproach = 9,               //!< 9
      Alarm_EStop = 10,                           //!< 10
      Alarm_HomingRequired = 11,                  //!< 11
      Alarm_LimitsEngaged = 12,                   //!< 12
      Alarm_ProbeProtect = 13,                    //!< 13
      Alarm_Spindle = 14,                         //!< 14
      Alarm_HomingFailAutoSquaringApproach = 15,  //!< 15
      Alarm_SelftestFailed = 16,                  //!< 16
      Alarm_MotorFault = 17,                      //!< 17
      Alarm_HomingFail = 18,                      //!< 18
      Alarm_ModbusException = 19,                 //!< 19
      Alarm_ExpanderException = 20,               //!< 20
      Alarm_NVS_Failed = 21,                      //!< 21
      Alarm_BufferOverflow = 22,                  //!< 22
      Alarm_Code_Cnt,
      // For internal use only: alarm without code or with a code that isn't
      // known. Outside of the controller codes(grblHAL uses 1-255 range, but
      // codes are assigned from 1 up).
      Alarm_Unknown = 0xFFu
    } alarm_code_t;

    // *************************************************************************
    // ***   Error Codes Enum   ************************************************
    // *************************************************************************
    // grblHAL codes are 8 bit(0-255). Pendant's internal codes are from
    // 0x100: they can never collide with a controller code.
    typedef enum : uint16_t
    {
      Status_OK = 0,
      Status_ExpectedCommandLetter = 1,
      Status_BadNumberFormat = 2,
      Status_InvalidStatement = 3,
      Status_NegativeValue = 4,
      Status_HomingDisabled = 5,
      Status_SettingStepPulseMin = 6,
      Status_SettingReadFail = 7,
      Status_IdleError = 8,
      Status_SystemGClock = 9,
      Status_SoftLimitError = 10,
      Status_Overflow = 11,
      Status_MaxStepRateExceeded = 12,
      Status_CheckDoor = 13,
      Status_LineLengthExceeded = 14,
      Status_TravelExceeded = 15,
      Status_InvalidJogCommand = 16,
      Status_SettingDisabledLaser = 17,
      Status_Reset = 18,
      Status_NonPositiveValue = 19,

      Status_GcodeUnsupportedCommand = 20,
      Status_GcodeModalGroupViolation = 21,
      Status_GcodeUndefinedFeedRate = 22,
      Status_GcodeCommandValueNotInteger = 23,
      Status_GcodeAxisCommandConflict = 24,
      Status_GcodeWordRepeated = 25,
      Status_GcodeNoAxisWords = 26,
      Status_GcodeInvalidLineNumber = 27,
      Status_GcodeValueWordMissing = 28,
      Status_GcodeUnsupportedCoordSys = 29,
      Status_GcodeG53InvalidMotionMode = 30,
      Status_GcodeAxisWordsExist = 31,
      Status_GcodeNoAxisWordsInPlane = 32,
      Status_GcodeInvalidTarget = 33,
      Status_GcodeArcRadiusError = 34,
      Status_GcodeNoOffsetsInPlane = 35,
      Status_GcodeUnusedWords = 36,
      Status_GcodeG43DynamicAxisError = 37,
      Status_GcodeIllegalToolTableEntry = 38,
      Status_GcodeValueOutOfRange = 39,
      Status_GcodeToolChangePending = 40,
      Status_GcodeSpindleNotRunning = 41,
      Status_GcodeIllegalPlane = 42,
      Status_GcodeMaxFeedRateExceeded = 43,
      Status_GcodeRPMOutOfRange = 44,
      Status_LimitsEngaged = 45,
      Status_HomingRequired = 46,
      Status_GCodeToolError = 47,
      Status_ValueWordConflict = 48,
      Status_SelfTestFailed = 49,
      Status_EStop = 50,
      Status_MotorFault = 51,
      Status_SettingValueOutOfRange = 52,
      Status_SettingDisabled = 53,
      Status_GcodeInvalidRetractPosition = 54,
      Status_IllegalHomingConfiguration = 55,
      Status_GCodeCoordSystemLocked = 56,
      Status_UnexpectedDemarcation = 57,
      Status_AuxiliaryPortUnavailable = 58,

      // Some error codes as defined in bdring's ESP32 port
      Status_SDMountError = 60,
      Status_FileReadError = 61,
      Status_FsFailedOpenDir = 62,
      Status_FSDirNotFound = 63,
      Status_SDNotMounted = 64,
      Status_FsNotMounted = 65,
      Status_FsReadOnly = 66,

      Status_BTInitError = 70,

      //
      Status_ExpressionUknownOp = 71,
      Status_ExpressionDivideByZero = 72,
      Status_ExpressionArgumentOutOfRange = 73,
      Status_ExpressionInvalidArgument = 74,
      Status_ExpressionSyntaxError = 75,
      Status_ExpressionInvalidResult = 76,

      Status_AuthenticationRequired = 77,
      Status_AccessDenied = 78,
      Status_NotAllowedCriticalEvent = 79,

      Status_FlowControlNotExecutingMacro = 80,
      Status_FlowControlSyntaxError = 81,
      Status_FlowControlStackOverflow = 82,
      Status_FlowControlOutOfMemory = 83,
      Status_FileOpenFailed = 84,
      Status_FsFormatFailed = 85,
      Status_AuxiliaryPortUnusable = 86,
      Status_ToolInSPindle = 87,
      Status_NoToolInSPindle = 88,
      Status_FileDeleteFailed = 89,
      Status_GcodeCutterCompActive = 90,
      Status_CutterCompConflict = 91,
      Status_CutterCompInvalid = 92,
      Status_GCodeBadComment = 93,
      Status_Code_Cnt,             // Number of codes in grbl_status_str

      Status_UserException = 253,

      // ***   For internal use only   *****************************************
      // The requested command was superseded by a later one, so its own outcome
      // was never observed. This is an UNKNOWN result and every caller must
      // treat it as a failure - never as "it must have worked". Do not add a
      // branch that accepts it as success: skipping a g-code line moves the
      // machine somewhere nobody asked for. The one exception is
      // IsStatusReceivedAfterCmd(), which asks a different question - did a
      // status report arrive after the command was sent - and never reports
      // success of the command itself. See abort_id there.
      Status_Next_Cmd_Executed = 0x100u,
      Status_Cmd_Not_Executed_Yet, // Requested command isn't send to controller yet
      Status_Comm_Error,           // We lost control or controller isn't responded in time to status request
      Status_Unhandled             // Controller sent a code that isn't valid
    } status_t;

    // *************************************************************************
    // ***   Mode of Operation Enum   ******************************************
    // *************************************************************************
    typedef enum : uint8_t
    {
      MODE_OF_OPERATION_MILL = 0u,
      MODE_OF_OPERATION_LASER,
      MODE_OF_OPERATION_LATHE,
      MODE_OF_OPERATION_CNT
    } mode_of_operation_t;

    // *************************************************************************
    // ***   Measurement system   **********************************************
    // *************************************************************************
    typedef enum : uint8_t
    {
      MEASUREMENT_SYSTEM_METRIC = 0u,
      MEASUREMENT_SYSTEM_IMPERIAL,
      MEASUREMENT_SYSTEM_ROTARY, // For rotary axis works in both systems
      MEASUREMENT_SYSTEM_CNT
    } measurement_system_t;

    // *************************************************************************
    // ***   Public: Get Instance   ********************************************
    // *************************************************************************
    static GrblComm& GetInstance(void);

    // *************************************************************************
    // ***   Public: Init GrblComm Task   **************************************
    // *************************************************************************
    Result InitTask(IUart& uart_in);

    // *************************************************************************
    // ***   Public: Setup function   ******************************************
    // *************************************************************************
    virtual Result Setup();

    // *************************************************************************
    // ***   Public: TimerExpired function   ***********************************
    // *************************************************************************
    virtual Result TimerExpired(uint32_t missed_cnt);

    // *************************************************************************
    // ***   Public: ProcessMessage function   *********************************
    // *************************************************************************
    virtual Result ProcessMessage();

    // *************************************************************************
    // ***   Public: GainControl function   ************************************
    // *************************************************************************
    void GainControl();

    // *************************************************************************
    // ***   Public: ReleaseControl function   *********************************
    // *************************************************************************
    void ReleaseControl();

    // *************************************************************************
    // ***   Public: GetFullControlMode function   *****************************
    // *************************************************************************
    inline bool GetFullControlMode() {return(NVM::GetInstance().GetValue(NVM::TX_CONTROL) == CTRL_FULL);}

    // *************************************************************************
    // ***   Public: IsInControl function   ************************************
    // *************************************************************************
    inline bool IsInControl() {return (grbl_mpgMode || GetFullControlMode());}

    // *************************************************************************
    // ***   Public: GetMpgMode function   *************************************
    // *************************************************************************
    inline bool GetMpgMode() {return grbl_mpgMode;}

    // *************************************************************************
    // ***   Public: GetMpgModeRequest function   ******************************
    // *************************************************************************
    inline bool GetMpgModeRequest() {return mpg_mode_request;}

    // *************************************************************************
    // ***   Public: GetNumberOfAxis function   ********************************
    // *************************************************************************
    inline uint32_t GetNumberOfAxis() {return number_of_axis;}

    // *************************************************************************
    // ***   Public: GetLimitedNumberOfAxis function   *************************
    // *************************************************************************
    inline uint32_t GetLimitedNumberOfAxis(uint32_t n) {return (((uint32_t)number_of_axis < n) ? number_of_axis : n);}

    // *************************************************************************
    // ***   Public: GetAxisName function   ************************************
    // *************************************************************************
    const char* const GetAxisName(uint8_t axis);

    // *************************************************************************
    // ***   Public: IsRotaryAxis function   ***********************************
    // *************************************************************************
    bool IsRotaryAxis(uint8_t axis);

    // *************************************************************************
    // ***   Public: GetState function   ***************************************
    // *************************************************************************
    inline state_t GetState() {return grbl_state;}

    // *************************************************************************
    // ***   Public: GetAlarm function   ***************************************
    // *************************************************************************
    // * Alarm code(alarm_code_t): Alarm_None without alarm, Alarm_Unknown if
    // * alarm has no code or the code isn't known
    inline uint8_t GetAlarm() {return grbl_alarm;}

    // *************************************************************************
    // ***   Public: GetPinsStr function   *************************************
    // *************************************************************************
    inline const char* const GetPinsStr() {return grbl_pins;}

    // *************************************************************************
    // ***   Public: IsPinsStrChanged function   *******************************
    // *************************************************************************
    bool IsPinsStrChanged() {bool ret = grbl_changed.pins; grbl_changed.pins = false; return ret;}

    // *************************************************************************
    // ***   Public: GetStateName function   ***********************************
    // *************************************************************************
    const char* const GetStateName(state_t state);

    // *************************************************************************
    // ***   Public: GetCurrentStateName function   ****************************
    // *************************************************************************
    inline const char* const GetCurrentStateName() {return GetStateName(grbl_state);}

    // *************************************************************************
    // ***   Public: GetStatusCode function   **********************************
    // *************************************************************************
    inline status_t GetStatusCode() {return grbl_status;}

    // *************************************************************************
    // ***   Public: GetStatusName function   **********************************
    // *************************************************************************
    const char* const GetStatusName(status_t status);

    // *************************************************************************
    // ***   Public: GetCurrentStatusName function   ***************************
    // *************************************************************************
    inline const char* const GetCurrentStatusName() {return GetStatusName(grbl_status);}

    // *************************************************************************
    // ***   Public: IsSettingsChanged function   ******************************
    // *************************************************************************
    bool IsSettingsChanged() {bool result = settings_changed; settings_changed = false; return result;}

    // *************************************************************************
    // ***   Public: GetMeasurementSystem function   ***************************
    // *************************************************************************
    inline uint8_t GetMeasurementSystem() {return measurement_system;}

    // *************************************************************************
    // ***   Public: IsMetric function   ***************************************
    // *************************************************************************
    inline bool IsMetric() {return (measurement_system == MEASUREMENT_SYSTEM_METRIC);}

    // *************************************************************************
    // ***   Public: GetUnitsScaler function   *********************************
    // *************************************************************************
    inline int32_t GetUnitsScaler(uint8_t ms) {return scaler[ms];}

    // *************************************************************************
    // ***   Public: GetReportUnitsScaler function   ***************************
    // *************************************************************************
    inline int32_t GetReportUnitsScaler() {return GetUnitsScaler(measurement_system);}

    // *************************************************************************
    // ***   Public: GetReportUnitsScaler function   ***************************
    // *************************************************************************
    inline int32_t GetReportUnitsScaler(uint8_t axis) {return (IsRotaryAxis(axis) ? scaler[MEASUREMENT_SYSTEM_ROTARY] : GetReportUnitsScaler());}

    // *************************************************************************
    // ***   Public: GetFeedScaler function   **********************************
    // *************************************************************************
    inline int32_t GetFeedScaler(uint8_t ms) {return ((ms == MEASUREMENT_SYSTEM_METRIC) ? 1 : 1);} // 1 mm/min or 1 inch/min or 1 degree/min

    // *************************************************************************
    // ***   Public: GetReportFeedScaler function   ****************************
    // *************************************************************************
    inline int32_t GetReportFeedScaler() {return GetFeedScaler(measurement_system);}

    // *************************************************************************
    // ***   Public: GetUnitsPrecision function   ******************************
    // *************************************************************************
    inline uint32_t GetUnitsPrecision(uint8_t ms) {return precision[ms];}

    // *************************************************************************
    // ***   Public: GetReportUnitsPrecision function   ************************
    // *************************************************************************
    inline uint32_t GetReportUnitsPrecision() {return GetUnitsPrecision(measurement_system);}

    // *************************************************************************
    // ***   Public: GetReportUnitsPrecision function   ************************
    // *************************************************************************
    inline uint32_t GetReportUnitsPrecision(uint8_t axis) {return (IsRotaryAxis(axis) ? precision[MEASUREMENT_SYSTEM_ROTARY] : GetReportUnitsPrecision());}

    // *************************************************************************
    // ***   Public: ConvertMetricToImperial function   ************************
    // *************************************************************************
    // Convert um to tenths(0.0001 inch), one tenth is 2.54 um. Result is
    // rounded to nearest: truncation makes a value that is exact in one
    // system come out one count short, and makes a value drift down every
    // time it is converted there and back.
    static inline int32_t ConvertMetricToImperial(int32_t metric) {return ((metric * 100 + ((metric >= 0) ? 127 : -127)) / 254);}

    // *************************************************************************
    // ***   Public: ConvertImperialToMetric function   ************************
    // *************************************************************************
    // Convert tenths(0.0001 inch) to um, rounded to nearest(see above)
    static inline int32_t ConvertImperialToMetric(int32_t imperial) {return ((imperial * 254 + ((imperial >= 0) ? 50 : -50)) / 100);}

    // *************************************************************************
    // ***   Public: ConvertMetricToUnits function   ***************************
    // *************************************************************************
    inline int32_t ConvertMetricToUnits(int32_t metric) {return (IsMetric() ? metric : ConvertMetricToImperial(metric));}

    // *************************************************************************
    // ***   Public: ConvertUnitsToMetric function   ***************************
    // *************************************************************************
    inline int32_t ConvertUnitsToMetric(int32_t units) {return (IsMetric() ? units : ConvertImperialToMetric(units));}

    // *************************************************************************
    // ***   Public: ConvertUnitsToImperial function   *************************
    // *************************************************************************
    inline int32_t ConvertUnitsToImperial(int32_t units) {return (IsMetric() ? ConvertMetricToImperial(units) : units);}

    // *************************************************************************
    // ***   Public: ConvertMetricFeedToUnitsX100 function   *******************
    // *************************************************************************
    // Convert feed in mm/min to feed * 100 in current report units(mm/min or
    // inches/min). Feed conversion is 1 inch = 25.4 mm, unlike position
    // conversion in ConvertMetricToUnits() which converts between fixed point
    // representations(1 um and 0.0001 inch).
    inline uint32_t ConvertMetricFeedToUnitsX100(uint32_t feed) {return (IsMetric() ? feed * 100u : feed * 1000u / 254u);}

    // *************************************************************************
    // ***   Public: ConvertUnitsFeedX100ToMetric function   *******************
    // *************************************************************************
    // Convert feed * 100 in current report units back to whole mm/min. Result
    // is rounded to make the conversion above reversible.
    inline uint32_t ConvertUnitsFeedX100ToMetric(uint32_t feed_x100) {return (IsMetric() ? (feed_x100 + 50u) / 100u : (feed_x100 * 254u + 500u) / 1000u);}

    // *************************************************************************
    // ***   Public: GetUnits function   ***************************************
    // *************************************************************************
    inline static const char* GetUnits(uint8_t ms) {return units[ms];}

    // *************************************************************************
    // ***   Public: GetFeedUnits function   ***********************************
    // *************************************************************************
    inline static const char* GetFeedUnits(uint8_t ms) {return feed_units[ms];}

    // *************************************************************************
    // ***   Public: GetReportUnits function   *********************************
    // *************************************************************************
    inline const char* GetReportUnits() {return GetUnits(measurement_system);}

    // *************************************************************************
    // ***   Public: GetReportUnits function   *********************************
    // *************************************************************************
    inline const char* GetReportUnits(uint8_t axis) {return (IsRotaryAxis(axis) ? units[MEASUREMENT_SYSTEM_ROTARY] : GetReportUnits());}

    // *************************************************************************
    // ***   Public: GetReportFeedUnits function   *****************************
    // *************************************************************************
    inline const char* GetReportFeedUnits() {return GetFeedUnits(measurement_system);}

    // *************************************************************************
    // ***   Public: GetReportFeedUnits function   *****************************
    // *************************************************************************
    inline const char* GetReportFeedUnits(uint8_t axis) {return (IsRotaryAxis(axis) ? feed_units[MEASUREMENT_SYSTEM_ROTARY] : GetReportFeedUnits());}

    // *************************************************************************
    // ***   Public: ValueToStringWithScaler function   ************************
    // *************************************************************************
    inline char* ValueToStringWithScaler(char* buf, uint32_t buf_size, int32_t val, int32_t scaler) {return ValueToString(buf, buf_size, val, scaler);}

    // *************************************************************************
    // ***   Public: ValueToStringWithReportScaler function   ******************
    // *************************************************************************
    inline char* ValueToStringWithReportScaler(char* buf, uint32_t buf_size, int32_t val) {return ValueToString(buf, buf_size, val, GetReportUnitsScaler());}

    // *************************************************************************
    // ***   Public: ValueToStringWithScalerAndUnits function   ****************
    // *************************************************************************
    inline char* ValueToStringWithScalerAndUnits(char* buf, uint32_t buf_size, int32_t val, int32_t scaler, const char* units, bool truncate = false) {return ValueToStringWithUnits(buf, buf_size, val, scaler, units, truncate);}

    // *************************************************************************
    // ***   Public: ValueToStringWithReportScalerAndUnits function   **********
    // *************************************************************************
    inline char* ValueToStringWithReportScalerAndUnits(char* buf, uint32_t buf_size, int32_t val) {return ValueToStringWithUnits(buf, buf_size, val, GetReportUnitsScaler(), GetReportUnits());}

    // *************************************************************************
    // ***   Public: GetModeOfOperation function   *****************************
    // *************************************************************************
    inline uint8_t GetModeOfOperation() {return mode_of_operation;}

    // *************************************************************************
    // ***   Public: IsHomingEnabled function   ********************************
    // *************************************************************************
    inline bool IsHomingEnabled() {return(homing & 0x0001u);}

    // *************************************************************************
    // ***   Public: GetAxisMachinePosition function   *************************
    // *************************************************************************
    int32_t GetAxisMachinePosition(uint8_t axis);

    // *************************************************************************
    // ***   Public: GetAxisPosition function   ********************************
    // *************************************************************************
    int32_t GetAxisPosition(uint8_t axis);

    // *************************************************************************
    // ***   Public: GetProbeMachinePosition function   ************************
    // *************************************************************************
    int32_t GetProbeMachinePosition(uint8_t axis);

    // *************************************************************************
    // ***   Public: IsProbeTriggered function   *******************************
    // *************************************************************************
    inline bool IsProbeTriggered() {return grbl_probe_triggered;}

    // *************************************************************************
    // ***   Public: IsProbeDataReceived function   ****************************
    // *************************************************************************
    // * Returns true if a [PRB:...] report was parsed since the last probe
    // * command was sent. Probe position getters return stale data otherwise.
    inline bool IsProbeDataReceived() {return grbl_probe_data_received;}

    // *************************************************************************
    // ***   Public: IsProbeSucceed function   *********************************
    // *************************************************************************
    // * Returns true if the last [PRB:...:n] report has the success suffix set,
    // * i.e. the probe actually contacted the workpiece during the command.
    inline bool IsProbeSucceed() {return grbl_probe_success;}

    // *************************************************************************
    // ***   Public: GetProbePosition function   *******************************
    // *************************************************************************
    int32_t GetProbePosition(uint8_t axis);

    // *************************************************************************
    // ***   Public: GetAxisMaxFeedX100   **************************************
    // *************************************************************************
    // * Returns axis maximum feed($110 + axis) in current report units per
    // * minute multiplied by 100 to match feed_x100 format used by jog
    // * functions. Returns 0 if setting isn't received from controller yet.
    uint32_t GetAxisMaxFeedX100(uint8_t axis);

    // *************************************************************************
    // ***   Public: GetToolLengthOffset function   ****************************
    // *************************************************************************
    inline int32_t GetToolLengthOffset() {return grbl_tool_length_offset[AXIS_Z].ToFixedPoint(GetReportUnitsScaler());}

    // *************************************************************************
    // ***   Public: GetCurrentTool function   *********************************
    // *************************************************************************
    // * Current tool from status report("|T:")
    inline uint32_t GetCurrentTool() {return grbl_tool;}

    // *************************************************************************
    // ***   Public: IsAtcPresent function   ***********************************
    // *************************************************************************
    // * Controller has ATC: "ATC=0"(offline) or "ATC=1"(online) in "$I" report
    inline bool IsAtcPresent() {return (atc_state != ATC_NONE);}

    // *************************************************************************
    // ***   Public: IsAtcOnline function   ************************************
    // *************************************************************************
    inline bool IsAtcOnline() {return (atc_state == ATC_ONLINE);}

    // *************************************************************************
    // ***   Public: GetToolTableCount function   ******************************
    // *************************************************************************
    // * Tools are 1 .. GetToolTableCount(), zero if there is no tool table
    inline uint32_t GetToolTableCount() {return tool_table_cnt;}

    // *************************************************************************
    // ***   Public: IsToolInTable function   **********************************
    // *************************************************************************
    inline bool IsToolInTable(uint32_t tool) {return (tool >= 1u) && (tool <= tool_table_cnt);}

    // *************************************************************************
    // ***   Public: IsToolUsable function   ***********************************
    // *************************************************************************
    // * Tool is in the table and has no offset on axes other than Z. The radius
    // * doesn't matter: tool length offset(G43) never uses it, only cutter
    // * compensation(G41/G42) does.
    inline bool IsToolUsable(uint32_t tool) {return IsToolInTable(tool) && (tool_usable_mask & (1u << (tool - 1u)));}

    // *************************************************************************
    // ***   Public: GetToolOffset function   **********************************
    // *************************************************************************
    // * Z offset of the tool in report units
    inline int32_t GetToolOffset(uint32_t tool) {return IsToolInTable(tool) ? tool_table_z[tool - 1u].ToFixedPoint(GetReportUnitsScaler()) : 0;}

    // *************************************************************************
    // ***   Public: GetToolRadius function   **********************************
    // *************************************************************************
    // * Radius of the tool as reported in "[T:...]", in report units. Zero for
    // * a tool that isn't in the table.
    inline Decimal32 GetToolRadius(uint32_t tool) {return IsToolInTable(tool) ? tool_table_r[tool - 1u] : Decimal32();}

    // *************************************************************************
    // ***   Public: GetLineNumber function   **********************************
    // *************************************************************************
    // Line number("Ln:") from the last status report: N word of the line that
    // is being executed. If nothing is in motion grblHAL reports the last
    // line parsed, but only since build 20260126 - before that such report
    // has no number at all. Zero if the report had none: it is also reported
    // only for lines sent with N word and only if it is enabled in $10.
    inline uint32_t GetLineNumber() {return grbl_line_number;}

    // *************************************************************************
    // ***   Public: ClearLineNumber function   ********************************
    // *************************************************************************
    // Forgets the line number: it is zero until the next status report that
    // has one. Used to tell the number of a new program from the number left
    // by the previous one.
    inline void ClearLineNumber() {grbl_line_number = 0u;}

    // *************************************************************************
    // ***   Public: GetFeedOverride function   ********************************
    // *************************************************************************
    inline int32_t GetFeedOverride() {return grbl_feed_override;}

    // *************************************************************************
    // ***   Public: GetSpeedOverride function   *******************************
    // *************************************************************************
    inline int32_t GetSpeedOverride() {return spindle_rpm_override;}

    // *************************************************************************
    // ***   Public: GetCoolantFlood function   ********************************
    // *************************************************************************
    inline bool GetCoolantFlood() {return coolant_flood;}

    // *************************************************************************
    // ***   Public: GetCoolantMist function   *********************************
    // *************************************************************************
    inline bool GetCoolantMist() {return coolant_mist;}

    // *************************************************************************
    // ***   Public: GetSpindleMaxSpeed function   *****************************
    // *************************************************************************
    inline uint16_t GetSpindleMaxSpeed() {return spindle_speed_max;}

    // *************************************************************************
    // ***   Public: GetSpindleMaxSpeed function   *****************************
    // *************************************************************************
    inline uint16_t GetSpindleMinSpeed() {return spindle_speed_min;}

    // *************************************************************************
    // ***   Public: IsSpindleRunning function   *******************************
    // *************************************************************************
    inline bool IsSpindleRunning() {return spindle_on;}

    // *************************************************************************
    // ***   Public: IsSpindleCCW function   ***********************************
    // *************************************************************************
    inline bool IsSpindleCCW() {return spindle_ccw;}

    // *************************************************************************
    // ***   Public: GetSpindleSpeed function   ********************************
    // *************************************************************************
    inline uint16_t GetSpindleSpeed() {return (uint16_t)spindle_rpm_programmed.ToFixedPoint(1u);}

    // *************************************************************************
    // ***   Public: GetSpindleActualSpeed function   **************************
    // *************************************************************************
    inline uint16_t GetSpindleActualSpeed() {return (uint16_t)spindle_rpm_actual.ToFixedPoint(1u);}

    // *************************************************************************
    // ***   Public: IsLatheDiameterMode function   ****************************
    // *************************************************************************
    inline bool IsLatheDiameterMode() {return grbl_xModeDiameter;}

    // *************************************************************************
    // ***   Public: IsWorkOffsetReportEnabled   *******************************
    // *************************************************************************
    inline bool IsWorkOffsetReportEnabled() {return (status_report_options & (1u << 5u));}

    // *************************************************************************
    // ***   Public: IsLineNumberReportEnabled   *******************************
    // *************************************************************************
    // Line number in status report is bit 2 of $10
    inline bool IsLineNumberReportEnabled() {return (status_report_options & (1u << 2u));}

    // *************************************************************************
    // ***   Public: IsRespondPending function   *******************************
    // *************************************************************************
    inline bool IsRespondPending() {return respond_pending;}

    // *************************************************************************
    // ***   Public: GetCmdResult   ********************************************
    // *************************************************************************
    status_t GetCmdResult(uint32_t id);

    // *************************************************************************
    // ***   Public: IsStatusReceivedAfterCmd   ********************************
    // *************************************************************************
    bool IsStatusReceivedAfterCmd(uint32_t id);

    // *************************************************************************
    // ***   Public: SendCmd   *************************************************
    // *************************************************************************
    // * Characters controller takes as realtime commands('!', '~', '?', control
    // * characters, bytes 0x80 and above) are sent as '_', tab as space.
    Result SendCmd(const char* cmd, uint32_t &id);

    // *************************************************************************
    // ***   Public: SendRealTimeCmd   *****************************************
    // *************************************************************************
    // * Priority command goes to the front of the queue(Stop, Hold, ...).
    // * Otherwise it goes after the commands already queued and is sent after
    // * them(CMD_TOOL_ACK has to follow the line sent before it).
    Result SendRealTimeCmd(uint8_t cmd, bool priority = true);

    // *************************************************************************
    // ***   Public: SendCmd   *************************************************
    // *************************************************************************
    inline Result SendCmd(const char* cmd) {uint32_t id = 0u; return SendCmd(cmd, id);} // TODO: remove! All callers have to receive ID... or may be not

    // *************************************************************************
    // ***   Public: UpdateStatus function   ***********************************
    // *************************************************************************
    void UpdateStatus();

    // *************************************************************************
    // ***   Public: Run   *****************************************************
    // *************************************************************************
    inline Result Run() {return SendRealTimeCmd(CMD_CYCLE_START);}

    // *************************************************************************
    // ***   Public: Hold   ****************************************************
    // *************************************************************************
    inline Result Hold() {return SendRealTimeCmd(CMD_FEED_HOLD);}

    // *************************************************************************
    // ***   Public: Stop   ****************************************************
    // *************************************************************************
    // Clears the last command status like Reset()/Unlock(): send_id advances,
    // so earlier commands still read Status_Next_Cmd_Executed and only the
    // send gate in ProcessMessage() reopens. This is the operator's recovery
    // from Status_Comm_Error(Nak, write failure) and from controller errors.
    inline Result Stop() {mutex.Lock(); grbl_status = Status_OK; respond_pending = false; AbandonCmdIds(); mutex.Release(); return SendRealTimeCmd(CMD_STOP);}

    // *************************************************************************
    // ***   Public: Reset   ***************************************************
    // *************************************************************************
    inline Result Reset() {mutex.Lock(); grbl_status = Status_OK; respond_pending = false; AbandonCmdIds(); mutex.Release(); return SendRealTimeCmd(CMD_RESET);}

    // *************************************************************************
    // ***   Public: FeedReset   ***********************************************
    // *************************************************************************
    inline Result FeedReset() {return SendRealTimeCmd(CMD_OVERRIDE_FEED_RESET);}

    // *************************************************************************
    // ***   Public: FeedCoarsePlus   ******************************************
    // *************************************************************************
    inline Result FeedCoarsePlus() {return SendRealTimeCmd(CMD_OVERRIDE_FEED_COARSE_PLUS);}

    // *************************************************************************
    // ***   Public: FeedCoarseMinus   *****************************************
    // *************************************************************************
    inline Result FeedCoarseMinus() {return SendRealTimeCmd(CMD_OVERRIDE_FEED_COARSE_MINUS);}

    // *************************************************************************
    // ***   Public: FeedFinePlus   ********************************************
    // *************************************************************************
    inline Result FeedFinePlus() {return SendRealTimeCmd(CMD_OVERRIDE_FEED_FINE_PLUS);}

    // *************************************************************************
    // ***   Public: FeedFineMinus   *******************************************
    // *************************************************************************
    inline Result FeedFineMinus() {return SendRealTimeCmd(CMD_OVERRIDE_FEED_FINE_MINUS);}

    // *************************************************************************
    // ***   Public: SpeedReset   **********************************************
    // *************************************************************************
    inline Result SpeedReset() {return SendRealTimeCmd(CMD_OVERRIDE_SPINDLE_RESET);}

    // *************************************************************************
    // ***   Public: SpeedCoarsePlus   *****************************************
    // *************************************************************************
    inline Result SpeedCoarsePlus() {return SendRealTimeCmd(CMD_OVERRIDE_SPINDLE_COARSE_PLUS);}

    // *************************************************************************
    // ***   Public: SpeedCoarseMinus   ****************************************
    // *************************************************************************
    inline Result SpeedCoarseMinus() {return SendRealTimeCmd(CMD_OVERRIDE_SPINDLE_COARSE_MINUS);}

    // *************************************************************************
    // ***   Public: SpeedFinePlus   *******************************************
    // *************************************************************************
    inline Result SpeedFinePlus() {return SendRealTimeCmd(CMD_OVERRIDE_SPINDLE_FINE_PLUS);}

    // *************************************************************************
    // ***   Public: SpeedFineMinus   ******************************************
    // *************************************************************************
    inline Result SpeedFineMinus() {return SendRealTimeCmd(CMD_OVERRIDE_SPINDLE_FINE_MINUS);}

    // *************************************************************************
    // ***   Public: CoolantFloodToggle   **************************************
    // *************************************************************************
    inline Result CoolantFloodToggle() {return SendRealTimeCmd(CMD_OVERRIDE_COOLANT_FLOOD_TOGGLE);}

    // *************************************************************************
    // ***   Public: CoolantMistToggle   ***************************************
    // *************************************************************************
    inline Result CoolantMistToggle() {return SendRealTimeCmd(CMD_OVERRIDE_COOLANT_MIST_TOGGLE);}

    // *************************************************************************
    // ***   Public: Unlock   **************************************************
    // *************************************************************************
    inline Result Unlock() {mutex.Lock(); grbl_status = Status_OK; respond_pending = false; AbandonCmdIds(); mutex.Release(); return SendCmd("$X\r");}

    // *************************************************************************
    // ***   Public: RequestControllerParameters   *****************************
    // *************************************************************************
    inline Result RequestControllerParameters() {return SendCmd("$I\r");}

    // *************************************************************************
    // ***   Public: RequestControllerSettings   *******************************
    // *************************************************************************
    inline Result RequestControllerSettings() {return SendCmd("$$\r");}

    // *************************************************************************
    // ***   Public: RequestOffsets   ******************************************
    // *************************************************************************
    inline Result RequestOffsets()  {return SendCmd("$#\r");}

    // *************************************************************************
    // ***   Public: Homing   **************************************************
    // *************************************************************************
    inline Result Homing() {return SendCmd("$H\r");}

    // *************************************************************************
    // ***   Public: SetAbsoluteMode   *****************************************
    // *************************************************************************
    inline Result SetAbsoluteMode() {return SendCmd("G90\r");}

    // *************************************************************************
    // ***   Public: SetIncrementalMode   **************************************
    // *************************************************************************
    inline Result SetIncrementalMode() {return SendCmd("G91\r");}

    // *************************************************************************
    // ***   Public: SetLatheRadiusMode   **************************************
    // *************************************************************************
    inline Result SetLatheRadiusMode() {return SendCmd("G8\r");}

    // *************************************************************************
    // ***   Public: SetLatheDiameterMode   ************************************
    // *************************************************************************
    inline Result SetLatheDiameterMode() {return SendCmd("G7\r");}

    // *************************************************************************
    // ***   Public: Jog   *****************************************************
    // *************************************************************************
    Result Jog(uint8_t axis, int32_t distance, uint32_t feed_x100, bool is_absolute);

    // *************************************************************************
    // ***   Public: JogInMachineCoodinates   **********************************
    // *************************************************************************
    Result JogInMachineCoodinates(uint8_t axis, int32_t distance, uint32_t feed_x100);

    // *************************************************************************
    // ***   Public: JogMultiple   *********************************************
    // *************************************************************************
    Result JogMultiple(int32_t distance_x, int32_t distance_y, int32_t distance_z, uint32_t feed_x100, bool is_absolute);

    // *************************************************************************
    // ***   Public: JogArcXY   ************************************************
    // *************************************************************************
    Result JogArcXYR(int32_t x, int32_t y, uint32_t r, uint32_t feed_x100, bool direction, bool is_absolute);

    // *************************************************************************
    // ***   Public: ZeroAxis   ************************************************
    // *************************************************************************
    Result ZeroAxis(uint8_t axis);

    // *************************************************************************
    // ***   Public: SetAxisPosition   *****************************************
    // *************************************************************************
    Result SetAxisPosition(uint8_t axis, int32_t position);

    // *************************************************************************
    // ***   Public: MoveAxis   ************************************************
    // *************************************************************************
    Result MoveAxis(uint8_t axis, int32_t distance, uint32_t feed_x100, uint32_t &id, bool is_absolute = true);

    // *************************************************************************
    // ***   Public: MoveAxisInMachineCoodinates   *****************************
    // *************************************************************************
    // * Moves axis to a machine position(G53): offsets(WCS, G92, tool length)
    // * don't change the target. Zero feed - rapid(G0), otherwise G1. Regular
    // * move, not jog: it has a command ID and a hold pauses it.
    Result MoveAxisInMachineCoodinates(uint8_t axis, int32_t position, uint32_t feed_x100, uint32_t &id);

    // *************************************************************************
    // ***   Public: ProbeAxisTowardWorkpiece   ********************************
    // *************************************************************************
    // * Position is a work position(is_absolute, G90) or a distance from the
    // * current position(G91). G38.x can't be used with G53: a distance is
    // * how a probe reaches a machine position, offsets don't change it.
    Result ProbeAxisTowardWorkpiece(uint8_t axis, int32_t position, uint32_t feed_x100, uint32_t &id, bool strict = true, bool is_absolute = true);

    // *************************************************************************
    // ***   Public: ProbeAxisAwayFromWorkpiece   ******************************
    // *************************************************************************
    // * Position - see ProbeAxisTowardWorkpiece()
    Result ProbeAxisAwayFromWorkpiece(uint8_t axis, int32_t position, uint32_t feed_x100, uint32_t &id, bool is_absolute = true);

    // *************************************************************************
    // ***   Public: SetToolLengthOffset   *************************************
    // *************************************************************************
    Result SetToolLengthOffset(int32_t offset);

    // *************************************************************************
    // ***   Public: ClearToolLengthOffset   ***********************************
    // *************************************************************************
    Result ClearToolLengthOffset();

    // *************************************************************************
    // ***   Public: SetToolTableOffset   **************************************
    // *************************************************************************
    // * G10 L1 P<tool> X0 Y0 Z<offset> ..., offset in effect isn't changed.
    // * The radius isn't sent, so the controller keeps it.
    Result SetToolTableOffset(uint32_t tool, int32_t offset, uint32_t &id);

    // *************************************************************************
    // ***   Public: SetToolTableRadius   **************************************
    // *************************************************************************
    // * G10 L1 P<tool> R<radius>: only the radius, offsets aren't changed.
    // * Radius in report units, sent with as many decimals as it has.
    Result SetToolTableRadius(uint32_t tool, Decimal32 radius, uint32_t &id);

    // *************************************************************************
    // ***   Public: ChangeTool   **********************************************
    // *************************************************************************
    // * T<tool> M6(ATC) or M61 Q<tool>, with G43 H<tool>(also zero offset).
    // * Tool 0 is no tool, with G49. Tool that isn't usable is refused.
    Result ChangeTool(uint32_t tool, uint32_t &id);

    // *************************************************************************
    // ***   Public: DeselectTool   ********************************************
    // *************************************************************************
    // * T0 M6 G49(ATC) or M61 Q0 G49
    inline Result DeselectTool(uint32_t &id) {return ChangeTool(0u, id);}

    // *************************************************************************
    // ***   Public: SetSpindleSpeed   *****************************************
    // *************************************************************************
    Result SetSpindleSpeed(int32_t speed, bool dir_ccw);

    // *************************************************************************
    // ***   Public: SetSpindleDirection   *************************************
    // *************************************************************************
    Result SetSpindleDirection(bool dir_ccw);

    // *************************************************************************
    // ***   Public: StopSpindle   *********************************************
    // *************************************************************************
    Result StopSpindle();

    // *************************************************************************
    // ***   Public: ValueToString function   **********************************
    // *************************************************************************
    char* ValueToString(char* buf, uint32_t buf_size, int32_t val, int32_t scaler);

    // *****************************************************************************
    // ***   Public: ValueToStringWithUnits function   *****************************
    // *****************************************************************************
    char* ValueToStringWithUnits(char* buf, uint32_t buf_size, int32_t val, int32_t scaler, const char* units, bool truncate = false);

  private:
    // Timer period
    static const uint32_t TASK_TIMER_PERIOD_MS = 1U;

    // Measurement system and rotational axis parameters
    static const int32_t scaler[MEASUREMENT_SYSTEM_CNT];
    static const uint8_t precision[MEASUREMENT_SYSTEM_CNT];
    static const char* const units[MEASUREMENT_SYSTEM_CNT];
    static const char* const feed_units[MEASUREMENT_SYSTEM_CNT];

    // Pointer to UART class
    IUart* uart = nullptr;

    // Buffer for transmit data
    uint8_t tx_buf[256u];
    // Buffer for receive data
    uint8_t rx_buf[512u];

    // Counter for received characters
    uint16_t rx_char_cnt = 0u;
    // Flag to skip bytes until next line feed character
    bool skip_until_lf = false;

    // Flag to show if we trying to gain control
    bool mpg_mode_request = false;

    // Command to request status. On MPG gain control request it would be replaced
    // request full status report command. Then it will reverted back.
    uint8_t status_request_command = CMD_STATUS_REPORT_LEGACY;
    // Copy of the status request command used as the transmit buffer: UART
    // Write() is DMA based and reads memory asynchronously, so it can't
    // transmit directly from status_request_command which is reverted right
    // after the write call.
    uint8_t status_request_tx_byte = CMD_STATUS_REPORT_LEGACY;
    // Flag show that status received after request. New status request will
    // not send until previous response received.
    bool status_received = true;
    // Flag show that we don't wait responses and can send another command.
    bool respond_pending = false;

    // When status last time was sent
    uint32_t status_tx_timestamp = 0u;
    // When status last time received
    uint32_t status_rx_timestamp = 0u;
    // When the status that was received last time was requested
    uint32_t status_req_timestamp = 0u;
    // When cmd was sent
    uint32_t cmd_tx_timestamp = 0u;
    // When ack last time received
    uint32_t cmd_rx_timestamp = 0u;

    // ID for next command
    uint32_t next_id = 1u;
    // ID of command that was send
    uint32_t send_id = 0u;
    // Commands with ID below this value are not known to have been sent and
    // run in order: they were abandoned(Stop/Reset/Unlock/ReleaseControl/link
    // recovery) or dropped without being transmitted. Commands at or above it
    // that were superseded by later ones really were sent, one after another,
    // each only after the previous one was acknowledged OK, so
    // IsStatusReceivedAfterCmd() may still answer for them. Only grows.
    uint32_t abort_id = 0u;

    // Both functions below must be called with the mutex locked: they are
    // called from two tasks(Stop/Reset/Unlock/ReleaseControl come from UI),
    // and abort_id is checked and written in two steps. The mutex isn't
    // recursive, so it is the caller who locks: some callers hold it already.

    // Give up on every command ID handed out so far. Every place that moves
    // send_id to next_id must come through here. abort_id is written first: a
    // reader that sees the new send_id then also sees the new abort_id.
    inline void AbandonCmdIds() {abort_id = next_id; send_id = next_id;}

    // Drop the command with this ID without transmitting it - the gate is
    // closed, the write failed or we are not in control - and make it the
    // newest ID. Same write order as above.
    inline void DropCmd(uint32_t id) {if(abort_id <= id) abort_id = id + 1u; send_id = id;}

    // *************************************************************************
    // ***   GRBL Data   *******************************************************
    // *************************************************************************
    // Flags union
    typedef union
    {
      uint32_t flags;
      struct
      {
        uint32_t mpg : 1, state : 1, pos : 1, offset : 1, await_ack : 1,
                 await_wco_ok : 1, leds : 1, dist : 1, message : 1, feed : 1,
                 rpm : 1, rpm_actual : 1, alarm : 1, error : 1, xmode : 1,
                 pins : 1, reset : 1, feed_override : 1, rapid_override : 1,
                 rpm_override : 1, probe: 1, tlo: 1, unassigned : 10;
      };
    } changes_t;

    // GRBL state
    state_t   grbl_state;
    uint8_t   grbl_substate;
    // Numbers reported by the controller are kept as decimals, exactly as
    // they were printed: 4.035 can't be stored in a binary float, and
    // converted to um it comes out as 4034. See ParseDecimal().
    Decimal32 grbl_position[AXIS_CNT];
    Decimal32 grbl_offset[AXIS_CNT];
    Decimal32 grbl_probe_position[AXIS_CNT];
    Decimal32 grbl_tool_length_offset[AXIS_CNT];
    int32_t   grbl_feed_override;
    int32_t   grbl_rapid_override;
    Decimal32 grbl_feed_rate;
    // Line number from the last status report, 0 if there was none
    uint32_t  grbl_line_number = 0u;
    bool      grbl_useWPos;
    bool      grbl_awaitWCO;
    bool      grbl_absDistance;
    bool      grbl_mpgMode = false;
    bool      grbl_xModeDiameter;
    bool      grbl_probe_triggered = false;
    // Set when a [PRB:...] report is parsed(unconditionally, unlike the
    // grbl_changed.probe flag which only reflects value changes). Cleared by
    // ProbeAxisTowardWorkpiece()/ProbeAxisAwayFromWorkpiece(), so a probing
    // sequence can verify the report for its command actually arrived
    // instead of silently using stale data from a previous probe.
    bool      grbl_probe_data_received = false;
    // Success flag from the ":n" suffix of the [PRB:...:n] report
    bool      grbl_probe_success = false;
    changes_t grbl_changed;
    changes_t grbl_received;
    uint8_t   grbl_alarm;
    status_t  grbl_status;
    char      grbl_pins[10];

    // Current tool
    uint32_t  grbl_tool = 0u;

    // ATC state from "$I" report
    typedef enum : uint8_t
    {
      ATC_NONE = 0u,
      ATC_OFFLINE,
      ATC_ONLINE
    } atc_state_t;
    atc_state_t atc_state = ATC_NONE;

    // Z offsets from "$#", index is tool - 1(grblHAL core table has 32 tools max)
    Decimal32 tool_table_z[32u];
    // Radius from "$#", same index. Kept for display and editing only.
    Decimal32 tool_table_r[32u];
    // Tools without offsets on axes other than Z, bit 0 is tool 1
    uint32_t tool_usable_mask = 0u;
    // Number of tools, updated at the end of "$#" so it doesn't change while received
    uint32_t tool_table_cnt = 0u;
    // Number of tools in "$#" that is being received
    uint32_t tool_table_rx_cnt = 0u;

    // Spindle state
    Decimal32 spindle_rpm_programmed;
    Decimal32 spindle_rpm_actual;
    bool    spindle_on;
    bool    spindle_ccw;
    int32_t spindle_rpm_override;

    // Coolant state
    bool coolant_flood;
    bool coolant_mist;

    // Flag to request settings
    bool request_settings = true;
    // Flag to show that settings changed
    bool settings_changed = false;

    // Number of axis
    int32_t number_of_axis = 3;
    // Rotary axis mask(XYZ always linear)
    uint8_t rotary_axis_mask = 0u;

    // Settings
    uint32_t status_report_options = 0u;
    uint8_t measurement_system = MEASUREMENT_SYSTEM_METRIC;
    uint8_t mode_of_operation = MODE_OF_OPERATION_CNT;
    uint16_t homing = 0u;
    uint16_t spindle_speed_max = 0u;
    uint16_t spindle_speed_min = 0u;
    // Maximum feed per axis($110..$115), always metric(mm/min or deg/min)
    Decimal32 axis_max_feed[AXIS_CNT];

    // Task queue message struct
    struct TaskQueueMsg
    {
      uint32_t id;
      uint8_t cmd[128];
    };

    // Buffer for received task message
    TaskQueueMsg rcv_msg;

    // Mutex for synchronize when reads data
    RtosMutex mutex;

    // Axis definition. This array must match the Axis_t enum plus one for unknown axis
    char axis_str[AXIS_CNT + 1u][2u] = {"X", "Y", "Z", "A", "B", "C", "*"};

    // Name tables are static constexpr: in flash, not in the object(RAM)

    // This array must match the grbl_state_t enum!
    static constexpr const char* grbl_state_str[STATE_CNT] =
    {"-----", "Idle", "Run", "Jog", "Hold", "Alarm", "Check", "Door", "Tool", "Home", "Sleep"};

    // *************************************************************************
    // ***   Alarm executor codes. Zero is reserved.   *************************
    // *************************************************************************
    // This array must match the alarm_code_t enum!
    static constexpr const char* grbl_alarm_str[Alarm_Code_Cnt + 1u] =
    {
      "None", "Hard Limit", "Soft Limit", "Abort Cycle", "Probe Fail Initial",
      "Probe Fail Contact", "Homing Fail Reset", "Homing Fail Door", "Fail Pulloff",
      "Homing Fail Approach", "EStop", "Homing Required", "Limits Engaged",
      "Probe Protect", "Spindle", "Homing Fail Auto Squaring Approach",
      "Selftest Failed", "Motor Fault", "Homing Fail", "Modbus Exception",
      "Expander Exception", "NVS Failed", "Buffer Overflow", "AlarmCodeCnt"
    };

    // This array must match the status_t enum codes 0 - Status_Code_Cnt - 1!
    // Codes that grblHAL doesn't use are empty. Other codes are named by
    // GetStatusName().
    static constexpr const char* grbl_status_str[Status_Code_Cnt] =
    {
     "OK", "Expected Command Letter", "Bad Number Format", "Invalid Statement", "Negative Value",
     "Homing Disabled", "Setting Step Pulse Min", "Setting Read Fail", "Idle Error", "System G Clock",
     "Soft Limit Error", "Overflow", "MaxStep Rate Exceeded", "Check Door", "Line Length Exceeded",
     "Travel Exceeded", "Invalid Jog Command", "Setting Disabled Laser", "Reset", "Non Positive Value",
     "Gcode Unsupported Command", "Gcode Modal Group Violation", "Gcode Undefined Feed Rate",
     "Gcode Command Value Not Integer", "Gcode Axis Command Conflict", "Gcode Word Repeated",
     "Gcode No Axis Words", "Gcode Invalid Line Number", "Gcode Value Word Missing",
     "Gcode Unsupported Coord Sys", "Gcode G53 Invalid Motion Mode", "Gcode Axis Words Exist",
     "Gcode No AxisWords In Plane", "Gcode Invalid Target", "Gcode Arc Radius Error",
     "Gcode No Offsets In Plane", "Gcode Unused Words", "Gcode G43 Dynamic Axis Error",
     "Gcode Illegal Tool Table Entry", "Gcode Value Out Of Range", "Gcode Tool Change Pending",
     "Gcode Spindle Not Running", "Gcode Illegal Plane", "Gcode Max Feed Rate Exceeded",
     "Gcode RPM Out Of Range", "Limits Engaged", "Homing Required", "GCode Tool Error",
     "Value Word Conflict", "Self Test Failed", "EStop", "Motor Fault", "Setting Value Out Of Range",
     "Setting Disabled", "Gcode Invalid Retract Position", "Illegal Homing Configuration",
     "GCode Coord System Locked", "Unexpected Demarcation", "Auxiliary Port Unavailable",
     "", // 59 isn't used
     "SD Mount Error", "File Read Error", "Fs Failed Open Dir", "Fs Dir Not Found", "SD Not Mounted",
     "Fs Not Mounted", "Fs Read Only",
     "", "", "", // 67 - 69 aren't used
     "BT Init Error", "Expression Uknown Op", "Expression Divide By Zero",
     "Expression Argument Out Of Range", "Expression Invalid Argument",
     "Expression Syntax Error", "Expression Invalid Result", "Authentication Required",
     "Access Denied", "Not Allowed Critical Event", "Flow Control Not Executing Macro",
     "Flow Control Syntax Error", "Flow Control Stack Overflow", "Flow Control Out Of Memory",
     "File Open Failed", "Fs Format Failed", "Auxiliary Port Unusable", "Tool In Spindle",
     "No Tool In Spindle", "File Delete Failed", "Gcode Cutter Comp Active",
     "Cutter Comp Conflict", "Cutter Comp Invalid", "GCode Bad Comment"
    };


    // *************************************************************************
    // ***   Private: GetMeasurementSystemGcode function   *********************
    // *************************************************************************
    const char* GetMeasurementSystemGcode() {return (IsMetric() ? "G21" : "G20");}

    // *************************************************************************
    // ***   Private: ToAlarmCode function   ***********************************
    // *************************************************************************
    // * Known controller alarm code as is, anything else - Alarm_Unknown
    static uint8_t ToAlarmCode(uint32_t code) {return ((code > Alarm_None) && (code < Alarm_Code_Cnt)) ? code : Alarm_Unknown;}

    // *************************************************************************
    // ***   Private: ProbeAxis function   *************************************
    // *************************************************************************
    // * Builds and sends a probe line: probe_cmd("G38.2".."G38.4") to a work
    // * position(G90) or a distance(G91)
    Result ProbeAxis(uint8_t axis, const char* probe_cmd, int32_t position, uint32_t feed_x100, uint32_t &id, bool is_absolute);

    // *************************************************************************
    // ***   Private: ParseState function   ************************************
    // *************************************************************************
    bool ParseState(char* data);

    // *************************************************************************
    // ***   Private: ParseDecimal function   **********************************
    // *************************************************************************
    // Text goes straight into a decimal number, with as many decimals as it
    // has. Returns true if the value changed.
    bool ParseDecimal(Decimal32& value, char* data);

    // *************************************************************************
    // ***   Private: ParseInt function   **************************************
    // *************************************************************************
    bool ParseInt(int32_t& value, char* data);

    // *************************************************************************
    // ***   Private: ParseSettings function   *********************************
    // *************************************************************************
    void ParseSettings(char* data);

    // *************************************************************************
    // ***   Private: ParseAxisData function   *********************************
    // *************************************************************************
    bool ParseAxisData(char* data, Decimal32 (&axis)[AXIS_CNT]);

    // *************************************************************************
    // ***   Private: ParseToolData function   *********************************
    // *************************************************************************
    void ParseToolData(char* data);

    // *************************************************************************
    // ***   Private: ParseProbeReport   ***************************************
    // *************************************************************************
    void ParseProbeReport(char* data);

    // *************************************************************************
    // ***   Private: ParseOffsets function   **********************************
    // *************************************************************************
    void ParseOffsets(char* data);

    // *************************************************************************
    // ***   Private: ParseOverrides function   ********************************
    // *************************************************************************
    void ParseOverrides(char* data);

    // *************************************************************************
    // ***   Private: ParseFeedSpeed function   ********************************
    // *************************************************************************
    void ParseFeedSpeed(char* data);

    // *************************************************************************
    // ***   Private: SendHostAnswer function   ********************************
    // *************************************************************************
    // * Sends ";$SMARTPENDANT:<answer>" to the host. Not a command: the host
    // * doesn't answer it with "ok".
    Result SendHostAnswer(const char* answer);

    // *************************************************************************
    // ***   Private: ParseHostCommand function   ******************************
    // *************************************************************************
    // * Command from a host program, the text after "[SMARTPENDANT:".
    void ParseHostCommand(const char* cmd);

    // *************************************************************************
    // ***   Private: NextField function   *************************************
    // *************************************************************************
    // * Field of a status report: terminates the field at the next '|' and
    // * returns the field after it, nullptr if this one is the last.
    static char* NextField(char* field);

    // *************************************************************************
    // ***   Private: ParseData function   *************************************
    // *************************************************************************
    void ParseData(void);

    // *************************************************************************
    // ***   Private: PollSerial function   ************************************
    // *************************************************************************
    void PollSerial(void);

    // *************************************************************************
    // ***   Private: GetNextId function   *************************************
    // *************************************************************************
    uint32_t GetNextId(void);

#if defined(SEND_DATA_TO_USB)
    // *************************************************************************
    // ***   Private: SendToUsb function   *************************************
    // *************************************************************************
    void SendToUsb(uint8_t* buf, uint32_t len);
#endif

    // *************************************************************************
    // ***   Private constructor   *********************************************
    // *************************************************************************
    GrblComm() : AppTask(GRBLCOMM_TASK_STACK_SIZE, GRBLCOMM_TASK_PRIORITY,
                            "GrblComm", 32U, sizeof(TaskQueueMsg), &rcv_msg,
                            TASK_TIMER_PERIOD_MS, true) {};
};

#endif
