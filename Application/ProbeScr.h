//******************************************************************************
//  @file ProbeScr.h
//  @author Nicolai Shlapunov
//
//  @details ProbeScr: User ProbeScr Class, header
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

#ifndef ProbeScr_h
#define ProbeScr_h

// *****************************************************************************
// ***   Includes   ************************************************************
// *****************************************************************************
#include "DevCore.h"

#include "IScreen.h"
#include "DataWindow.h"
#include "GrblComm.h"
#include "InputDrv.h"
#include "Tabs.h"
#include "MsgBox.h"
#include "ChangeValueBox.h"

// *****************************************************************************
// ***   Local const variables   ***********************************************
// *****************************************************************************

// *****************************************************************************
// ***   Defines   *************************************************************
// *****************************************************************************
#define BG_Z (100)

// *****************************************************************************
// *****************************************************************************
// ***   ProbeScr Class   ******************************************************
// *****************************************************************************
// *****************************************************************************
class ProbeScr : public IScreen
{
  public:
    // *************************************************************************
    // ***   Get Instance   ****************************************************
    // *************************************************************************
    static ProbeScr& GetInstance();

    // *************************************************************************
    // ***   Setup function   **************************************************
    // *************************************************************************
    virtual Result Setup(int32_t y, int32_t height);

    // *************************************************************************
    // ***   Public: Show   ****************************************************
    // *************************************************************************
    virtual Result Show();

    // *************************************************************************
    // ***   Public: Hide   ****************************************************
    // *************************************************************************
    virtual Result Hide();

    // *************************************************************************
    // ***   Public: TimerExpired   ********************************************
    // *************************************************************************
    virtual Result TimerExpired(uint32_t interval);

    // *************************************************************************
    // ***   Public: ProcessCallback   *****************************************
    // *************************************************************************
    virtual Result ProcessCallback(const void* ptr);

    // *************************************************************************
    // ***   Public: EnableScreenChange function   *****************************
    // *************************************************************************
    void EnableScreenChange();

    // *************************************************************************
    // ***   Public: DisableScreenChange function   ****************************
    // *************************************************************************
    void DisableScreenChange();

    // *************************************************************************
    // ***   Public: IsAutoTurn function   *************************************
    // *************************************************************************
    bool IsAutoTurn();

    // *************************************************************************
    // ***   Public: TurnProbe function   **************************************
    // *************************************************************************
    Result TurnProbe(int32_t dir, uint32_t& id);

  private:
    static const uint8_t BORDER_W = 4u;

    // Pages
    Tabs tabs;

    // Pointers to screens
    IScreen* tab[16u] = {0};
    // Screen counter
    uint32_t tabs_cnt = 0u;
    // Current screen index
    uint32_t tab_idx = 0u;

    // Soft Buttons
    UiButton& left_btn;
    UiButton& right_btn;

    // Display driver instance
    DisplayDrv& display_drv = DisplayDrv::GetInstance();
    // GRBL Communication Interface instance
    GrblComm& grbl_comm = GrblComm::GetInstance();

    // Button callback entry
    InputDrv::CallbackListEntry btn_cble;

    // *************************************************************************
    // ***   Private: ProcessButtonCallback function   *************************
    // *************************************************************************
    static Result ProcessButtonCallback(ProbeScr* obj_ptr, void* ptr);

    // *************************************************************************
    // ***   Private: ChangeTab function   *************************************
    // *************************************************************************
    void ChangeTab(uint8_t tabn);

    // *************************************************************************
    // ***   Private constructor   *********************************************
    // *************************************************************************
    ProbeScr();
};

// *****************************************************************************
// *****************************************************************************
// ***   CenterFinderTab Class   ***********************************************
// *****************************************************************************
// *****************************************************************************
class CenterFinderTab : public IScreen
{
  public:
    // *************************************************************************
    // ***   Get Instance   ****************************************************
    // *************************************************************************
    static CenterFinderTab& GetInstance();

    // *************************************************************************
    // ***   Setup function   **************************************************
    // *************************************************************************
    virtual Result Setup(int32_t y, int32_t height);

    // *************************************************************************
    // ***   Public: Show   ****************************************************
    // *************************************************************************
    virtual Result Show();

    // *************************************************************************
    // ***   Public: Hide   ****************************************************
    // *************************************************************************
    virtual Result Hide();

    // *************************************************************************
    // ***   Public: TimerExpired   ********************************************
    // *************************************************************************
    virtual Result TimerExpired(uint32_t interval);

    // *************************************************************************
    // ***   Public: ProcessCallback   *****************************************
    // *************************************************************************
    virtual Result ProcessCallback(const void* ptr);

  private:
    static const uint8_t BORDER_W = 4u;

    // Enum to track state
    typedef enum
    {
      PROBE_START,
      PROBE_X_MIN,
      PROBE_X_MAX,
      PROBE_Y_MIN,
      PROBE_Y_MAX,
      PROBE_DONE,
      PROBE_CNT
    } probe_state_t;

    // Enum to track state
    typedef enum
    {
      PROBE_LINE_START,
      PROBE_LINE_MOVE,
      PROBE_LINE_DIVE,
      PROBE_LINE_FAST,
      PROBE_LINE_FAST_RETURN,
      PROBE_LINE_SLOW,
      PROBE_LINE_RESULT_READY, // <- this state allow to replace safe_pos with calculated center for example
      PROBE_LINE_SLOW_RETURN,
      PROBE_LINE_ASCEND,
      PROBE_LINE_RETURN,
      PROBE_LINE_CNT
    } probe_line_state_t;
    // Current state
    probe_state_t state = PROBE_CNT;
    probe_line_state_t line_state = PROBE_LINE_CNT;

    // Enum to track iteration
    typedef enum
    {
      PROBE_ITERATION_FIRST,
      PROBE_ITERATION_MSGBOX_SHOW,
      PROBE_ITERATION_TURN,
      PROBE_ITERATION_SECOND,
      PROBE_ITERATION_TURN_BACK,
      PROBE_ITERATION_CNT
    } probe_iteration_t;
    // Iteration
    probe_iteration_t iteration = PROBE_ITERATION_CNT;

    // X & Y positions. All positions a sequence keeps are machine coordinates:
    // offsets can change between steps(GUI touch-off, G92, WCS, tool length).
    // Moves to them use G53; probing can't, it goes to them as a distance from
    // the current machine position(G91).
    int32_t x_min_pos = 0;
    int32_t y_min_pos = 0;
    int32_t x_max_pos = 0;
    int32_t y_max_pos = 0;
    int32_t x_safe_pos = 0;
    int32_t y_safe_pos = 0;
    // X & Y distances
    int32_t x_distance = 0u;
    int32_t y_distance = 0u;
    int32_t distance_diviation = 0;
    // Copy of x_safe_pos and y_safe_pos for precise measurements
    int32_t x_first_iteration_pos = 0;
    int32_t y_first_iteration_pos = 0;
    // Safe Z position for outside line sequence
    int32_t z_safe_pos = 0;
    // Deferred error flag for outside line sequence
    bool line_error = false;

    // ID to track send message
    uint32_t cmd_id = 0u;

    // Current GRBL state to detect changes
    GrblComm::state_t grbl_state = GrblComm::UNKNOWN;

    // Data windows to show real position
    DataWindow dw_real[3u];
    // String for caption
    String dw_real_name[NumberOf(dw_real)];

    // Data windows for clearance
    DataWindow dw_clearance;
    String dw_clearance_name;
    // Data windows for distance
    DataWindow dw_distance;
    String dw_distance_name;

    // String for data
    String data_str[3u];
    char data_str_buf[NumberOf(data_str)][64] = {0};

    // Buttons to select type of measurement
    UiButton inside_btn;
    UiButton outside_btn;

    // Button for precise measurement
    UiButton precise_btn;

    // Message box for pop up request to turn probe 180 degrees
    MsgBox& msg_box;

    // Display driver instance
    DisplayDrv& display_drv = DisplayDrv::GetInstance();
    // GRBL Communication Interface instance
    GrblComm& grbl_comm = GrblComm::GetInstance();

    // Encoder callback entry
    InputDrv::CallbackListEntry enc_cble;

    // *************************************************************************
    // ***   Private: ResetProbeSequence function   ****************************
    // *************************************************************************
    void ResetProbeSequence();

    // *************************************************************************
    // ***   Private: ProcessEncoderCallback function   ************************
    // *************************************************************************
    static Result ProcessEncoderCallback(CenterFinderTab* obj_ptr, void* ptr);

    // *************************************************************************
    // ***   ProbeLineSequence function   **************************************
    // *************************************************************************
    Result ProbeLineSequence(probe_line_state_t& state, uint8_t axis, int32_t dir, int32_t& safe_pos, int32_t& measured_pos);

    // *************************************************************************
    // ***   ProbeInsideLineSequence function   ********************************
    // *************************************************************************
    Result ProbeInsideLineSequence(probe_line_state_t& state, uint8_t axis, int32_t dir, int32_t& safe_pos, int32_t& measured_pos);

    // *************************************************************************
    // ***   ProbeOutsideLineSequence function   *******************************
    // *************************************************************************
    Result ProbeOutsideLineSequence(probe_line_state_t& state, uint8_t axis, int32_t dir, int32_t len, int32_t dive, int32_t& safe_pos, int32_t& measured_pos);

    // *************************************************************************
    // ***   Private constructor   *********************************************
    // *************************************************************************
    CenterFinderTab();
};

// *****************************************************************************
// *****************************************************************************
// ***   EdgeFinderTab Class   *************************************************
// *****************************************************************************
// *****************************************************************************
class EdgeFinderTab : public IScreen
{
  public:
    // *************************************************************************
    // ***   Get Instance   ****************************************************
    // *************************************************************************
    static EdgeFinderTab& GetInstance();

    // *************************************************************************
    // ***   Setup function   **************************************************
    // *************************************************************************
    virtual Result Setup(int32_t y, int32_t height);

    // *************************************************************************
    // ***   Public: Show   ****************************************************
    // *************************************************************************
    virtual Result Show();

    // *************************************************************************
    // ***   Public: Hide   ****************************************************
    // *************************************************************************
    virtual Result Hide();

    // *************************************************************************
    // ***   Public: TimerExpired   ********************************************
    // *************************************************************************
    virtual Result TimerExpired(uint32_t interval);

    // *************************************************************************
    // ***   Public: ProcessCallback   *****************************************
    // *************************************************************************
    virtual Result ProcessCallback(const void* ptr);

  private:
    static const uint8_t BORDER_W = 4u;

    // Enum to track state
    typedef enum
    {
      PROBE_START,
      PROBE_MOVE,
      PROBE_DIVE,
      PROBE_FAST,
      PROBE_FAST_RETURN,
      PROBE_SLOW,
      PROBE_RESULT_READY, // <- this state allow to replace safe_pos with calculated center for example
      PROBE_SLOW_RETURN,
      PROBE_ASCEND,
      PROBE_RETURN,
      PROBE_CNT
    } probe_state_t;
    // Current state
    probe_state_t state = PROBE_CNT;

    // Enum to track iteration
    typedef enum
    {
      PROBE_ITERATION_FIRST,
      PROBE_ITERATION_MSGBOX_SHOW,
      PROBE_ITERATION_TURN,
      PROBE_ITERATION_SECOND,
      PROBE_ITERATION_TURN_BACK,
      PROBE_ITERATION_CNT
    } probe_iteration_t;
    // Iteration
    probe_iteration_t iteration = PROBE_ITERATION_CNT;

    // Current probing axis
    uint8_t axis = GrblComm::AXIS_CNT;
    // Current probing direction(+1/-1)
    int8_t dir = 0;
    // Measured position. Positions below are machine coordinates, see the
    // Center finder tab.
    int32_t measured_pos = 0;
    // Measured position during first iteration
    int32_t first_iteration_measured_pos = 0;
    // Safe position(from which probing started)
    int32_t safe_pos = 0;

    // ID to track send message
    uint32_t cmd_id = 0u;

    // Current GRBL state to detect changes
    GrblComm::state_t grbl_state = GrblComm::UNKNOWN;

    // Data windows to show real position
    DataWindow dw_real[3u];
    // String for caption
    String dw_real_name[NumberOf(dw_real)];

    // Data windows for clearance
    DataWindow dw_clearance;
    String dw_clearance_name;
    // Data windows for distance
    DataWindow dw_tip_diameter;
    String dw_tip_diameter_name;

    // Buttons to select type of measurement
    UiButton plus_btn;
    UiButton minus_btn;

    // Button for precise measurement
    UiButton precise_btn;

    // Message box for pop up request to turn probe 180 degrees
    MsgBox& msg_box;

    // Display driver instance
    DisplayDrv& display_drv = DisplayDrv::GetInstance();
    // GRBL Communication Interface instance
    GrblComm& grbl_comm = GrblComm::GetInstance();

    // Encoder callback entry
    InputDrv::CallbackListEntry enc_cble;

    // *************************************************************************
    // ***   Private: ResetProbeSequence function   ****************************
    // *************************************************************************
    void ResetProbeSequence();

    // *************************************************************************
    // ***   Private: ProcessEncoderCallback function   ************************
    // *************************************************************************
    static Result ProcessEncoderCallback(EdgeFinderTab* obj_ptr, void* ptr);

    // *************************************************************************
    // ***   Private constructor   *********************************************
    // *************************************************************************
    EdgeFinderTab();
};

// *****************************************************************************
// *****************************************************************************
// ***   ToolOffsetTab Class   *************************************************
// *****************************************************************************
// *****************************************************************************
class ToolOffsetTab : public IScreen
{
  public:
    // *************************************************************************
    // ***   Get Instance   ****************************************************
    // *************************************************************************
    static ToolOffsetTab& GetInstance();

    // *************************************************************************
    // ***   Setup function   **************************************************
    // *************************************************************************
    virtual Result Setup(int32_t y, int32_t height);

    // *************************************************************************
    // ***   Public: Show   ****************************************************
    // *************************************************************************
    virtual Result Show();

    // *************************************************************************
    // ***   Public: Hide   ****************************************************
    // *************************************************************************
    virtual Result Hide();

    // *************************************************************************
    // ***   Public: TimerExpired   ********************************************
    // *************************************************************************
    virtual Result TimerExpired(uint32_t interval);

    // *************************************************************************
    // ***   Public: ProcessCallback   *****************************************
    // *************************************************************************
    virtual Result ProcessCallback(const void* ptr);

  private:
    static const uint8_t BORDER_W = 4u;

    // ID of the change box: what is entered
    static const uint32_t CHANGE_OFFSET = 0u;
    static const uint32_t CHANGE_DIAMETER = 1u;

    // Enum to track state
    typedef enum
    {
      PROBE_BASE,
      PROBE_TOOL,
      PROBE_CNT
    } state_t;

    // Current state
    state_t state = PROBE_CNT;
    // Tool change before probing is in progress
    bool tool_change = false;

    // Z position before probing
    int32_t z_position = 0u;

    // Tool table is used, without it offset is set directly(G43.1)
    bool table_mode = false;
    // Selected tool from the tool table
    uint32_t tool = 1u;
    // Tool in the caption, zero if caption is empty
    uint32_t shown_tool = 0u;
    // Buffer for tool caption
    char name_tool_str[16u] = {0};
    // Buffer for the title of the diameter box
    char diameter_title_str[16u] = {0};

    // Current selected axis
    // Scale to move axis
    GrblComm::Axis_t axis = GrblComm::AXIS_CNT;
    // ID to track send message
    uint32_t cmd_id = 0u;

    // Current GRBL state to detect changes
    GrblComm::state_t grbl_state = GrblComm::UNKNOWN;

    // String for caption
    String name_tool;
    // Data windows to show tool offset
    DataWindow dw_tool;

    // Caption of the diameter window
    String name_diameter;
    // Data window to show and enter tool diameter(tool table only)
    DataWindow dw_diameter;

    // String for caption
    String name_base;
    // Data windows to show tool offset
    DataWindow dw_base;

    // Buttons to measure offset
    UiButton get_offset_btn;
    // Buttons to clear offset
    UiButton clear_offset_btn;
    // Buttons to measure base
    UiButton get_base_btn;

    // Base position validity flag: set by a successful base measurement,
    // cleared at boot/setup and when machine coordinates can shift
    // (controller reboot or re-homing). Tool offset measurement is the
    // difference to the base, so it must be refused while base is invalid.
    bool base_valid = false;

    // Message box for errors
    MsgBox& msg_box;
    // Box to enter tool offset
    ChangeValueBox& change_box;

    // Display driver instance
    DisplayDrv& display_drv = DisplayDrv::GetInstance();
    // GRBL Communication Interface instance
    GrblComm& grbl_comm = GrblComm::GetInstance();

    // Encoder callback entry
    InputDrv::CallbackListEntry enc_cble;

    // *************************************************************************
    // ***   Private: UpdateMode function   ************************************
    // *************************************************************************
    void UpdateMode(bool force);

    // *************************************************************************
    // ***   Private: GetToolDiameter function   *******************************
    // *************************************************************************
    // * Diameter of the tool in report units: twice the radius, rounded.
    int32_t GetToolDiameter(uint32_t t);

    // *************************************************************************
    // ***   Private: UpdateToolName function   ********************************
    // *************************************************************************
    void UpdateToolName();

    // *************************************************************************
    // ***   Private: ApplyTool function   *************************************
    // *************************************************************************
    Result ApplyTool(uint32_t t, uint32_t& id);

    // *************************************************************************
    // ***   Private: ShowError function   *************************************
    // *************************************************************************
    void ShowError(const char* text);

    // *************************************************************************
    // ***   Private: ShowToolChangeError function   ***************************
    // *************************************************************************
    // * Tool change is refused: why
    void ShowToolChangeError();

    // *************************************************************************
    // ***   Private: ClearToolName function   *********************************
    // *************************************************************************
    void ClearToolName();

    // *************************************************************************
    // ***   Private: StopProbing function   ***********************************
    // *************************************************************************
    void StopProbing();

    // *************************************************************************
    // ***   Private: ProcessEncoderCallback function   ************************
    // *************************************************************************
    static Result ProcessEncoderCallback(ToolOffsetTab* obj_ptr, void* ptr);

    // *************************************************************************
    // ***   Private constructor   *********************************************
    // *************************************************************************
    ToolOffsetTab();
};

#endif
