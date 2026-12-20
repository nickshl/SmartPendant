//******************************************************************************
//  @file ProbeScr.cpp
//  @author Nicolai Shlapunov
//
//  @details ProbeScr: User ProbeScr Class, implementation
//
//  @copyright Copyright (c) 2016, Devtronic & Nicolai Shlapunov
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

// *****************************************************************************
// ***   Includes   ************************************************************
// *****************************************************************************
#include "ProbeScr.h"

#include "Application.h"

// *****************************************************************************
// ***   Get Instance   ********************************************************
// *****************************************************************************
ProbeScr& ProbeScr::GetInstance()
{
  static ProbeScr probescr;
  return probescr;
}

// *****************************************************************************
// ***   ProbeScr Setup   ******************************************************
// *****************************************************************************
Result ProbeScr::Setup(int32_t y, int32_t height)
{
  // Tabs for screens(first call to set parameters)
  tabs.SetParams(0, y, display_drv.GetScreenW(), 40, Tabs::MAX_TABS);
  // Screens & Captions
  tabs_cnt = 0u; // Clear tabs since Setup() can be called multiple times
  // Fill tabs
  tabs.SetText(tabs_cnt, "Center", "Finder", Font_10x18::GetInstance());
  tab[tabs_cnt++] = &CenterFinderTab::GetInstance();
  tabs.SetText(tabs_cnt, "Edge", "Finder", Font_10x18::GetInstance());
  tab[tabs_cnt++] = &EdgeFinderTab::GetInstance();
  tabs.SetText(tabs_cnt, "Tool", "Offset", Font_10x18::GetInstance());
  tab[tabs_cnt++] = &ToolOffsetTab::GetInstance();
  // Tabs for screens(second call to resize to actual numbers of pages)
  tabs.SetParams(0, y, display_drv.GetScreenW(), 40, tabs_cnt);
  // Set callback
  tabs.SetCallback(AppTask::GetCurrent());

  // Setup all screens
  for(uint32_t i = 0u; i < tabs_cnt; i++)
  {
    tab[i]->Setup(y + 40, height - 40);
  }

  // Set index
  tab_idx = 0u;

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Show   ****************************************************************
// *****************************************************************************
Result ProbeScr::Show()
{
  // Show tabs
  tabs.Show(2000);

  // Soft Buttons
  left_btn.Show(102);
  right_btn.Show(102);

  // Set callback handler for left and right buttons
  InputDrv::GetInstance().AddButtonsCallbackHandler(AppTask::GetCurrent(), reinterpret_cast<CallbackPtr>(ProcessButtonCallback), this, InputDrv::BTNM_LEFT_DOWN | InputDrv::BTNM_RIGHT_DOWN, btn_cble);

  // Show screen
  tab[tab_idx]->Show();

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Hide   ****************************************************************
// *****************************************************************************
Result ProbeScr::Hide()
{
  // Delete buttons callback handler
  InputDrv::GetInstance().DeleteButtonsCallbackHandler(btn_cble);

  // Show tabs
  tabs.Hide();

  // Soft Buttons
  left_btn.Hide();
  right_btn.Hide();

  // Hide screen
  tab[tab_idx]->Hide();

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   TimerExpired function   ***********************************************
// *****************************************************************************
Result ProbeScr::TimerExpired(uint32_t interval)
{
  Result result = Result::RESULT_OK;

  // Update right button text
  Application::GetInstance().UpdateRightButtonText();

  // Process timer
  tab[tab_idx]->TimerExpired(interval);

  // Return ok - we don't check semaphore give error, because we don't need to.
  return result;
}

// *****************************************************************************
// ***   ProcessCallback function   ********************************************
// *****************************************************************************
Result ProbeScr::ProcessCallback(const void* ptr)
{
  Result result = Result::RESULT_OK;

  if(ptr == &right_btn)
  {
    result = Result::ERR_UNHANDLED_REQUEST; // For Application to handle it
  }
  else if(ptr == &tabs) // Change tab when another tab selected
  {
    ChangeTab(tabs.GetSelectedTab());
  }
  else
  {
    result = tab[tab_idx]->ProcessCallback(ptr);
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Public: EnableScreenChange function   *********************************
// *****************************************************************************
void ProbeScr::EnableScreenChange()
{
  tabs.Enable();
  Application::GetInstance().EnableScreenChange();
}

// *****************************************************************************
// ***   Public: DisableScreenChange function   ********************************
// *****************************************************************************
void ProbeScr::DisableScreenChange()
{
  tabs.Disable();
  Application::GetInstance().DisableScreenChange();
}

// *****************************************************************************
// ***   Public: IsAutoTurn function   *****************************************
// *****************************************************************************
bool ProbeScr::IsAutoTurn()
{
  // Spindle servo is a rotary axis: it holds the spindle, probe can't be turned by hand
  return grbl_comm.IsRotaryAxis(NVM::GetInstance().GetValue(NVM::PROBE_SPINDLE_AXIS));
}

// *****************************************************************************
// ***   Public: TurnProbe function   ******************************************
// *****************************************************************************
Result ProbeScr::TurnProbe(int32_t dir, uint32_t& id)
{
  // Speed in deg/s, sign is direction of the first turn
  int32_t speed = NVM::GetInstance().GetValue(NVM::PROBE_SPINDLE_SPEED);
  if(speed < 0) dir = -dir;
  // Relative: half turn to absolute target is ambiguous if controller takes the shortest path
  // Feed move, not jog: jog has no command ID and JOG state aborts the sequence
  return grbl_comm.MoveAxis(NVM::GetInstance().GetValue(NVM::PROBE_SPINDLE_AXIS), 180 * dir * grbl_comm.GetUnitsScaler(GrblComm::MEASUREMENT_SYSTEM_ROTARY), abs(speed) * 60u * 100u, id, false);
}

// *****************************************************************************
// ***   Private: ProcessButtonCallback function   *****************************
// *****************************************************************************
Result ProbeScr::ProcessButtonCallback(ProbeScr* obj_ptr, void* ptr)
{
  Result result = Result::ERR_NULL_PTR;

  // Check pointer
  if(obj_ptr != nullptr)
  {
    // Cast pointer to "this". Since we can't use non-static members as callback,
    // we have to provide pinter to object.
    ProbeScr& ths = *obj_ptr;
    // Get pressed button
    InputDrv::ButtonCallbackData btn = *((InputDrv::ButtonCallbackData*)ptr);

    // Change tab on button release only
    if((ths.tabs.IsEnabled()) && (btn.state == false))
    {
      // Buttons to switch tabs
      if(btn.btn == InputDrv::BTN_LEFT_DOWN)
      {
        if(ths.tab_idx > 0u) ths.ChangeTab(ths.tab_idx - 1u);
      }
      else if(btn.btn == InputDrv::BTN_RIGHT_DOWN)
      {
        if(ths.tab_idx < ths.tabs_cnt - 1u) ths.ChangeTab(ths.tab_idx + 1u);
      }
      else
      {
        ; // Do nothing - MISRA rule
      }
    }

    // Set ok result
    result = Result::RESULT_OK;
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: ChangeTab function   *****************************************
// *****************************************************************************
void ProbeScr::ChangeTab(uint8_t tabn)
{
  // Hide old screen
  tab[tab_idx]->Hide();
  // Save scale to control
  tab_idx = tabn;
  // Set new page
  tabs.SetSelectedTab(tab_idx);
  // Show new screen
  tab[tab_idx]->Show();
}

// *****************************************************************************
// ***   Private constructor   *************************************************
// *****************************************************************************
ProbeScr::ProbeScr() : left_btn(Application::GetInstance().GetLeftButton()),
                       right_btn(Application::GetInstance().GetRightButton()) {};

// *****************************************************************************
// *****************************************************************************
// ***   CENTER FINDER TAB   ***************************************************
// *****************************************************************************
// *****************************************************************************

// *****************************************************************************
// ***   Get Instance   ********************************************************
// *****************************************************************************
CenterFinderTab& CenterFinderTab::GetInstance()
{
  static CenterFinderTab center_finder_tab;
  return center_finder_tab;
}

// *****************************************************************************
// ***   CenterFinderTab Setup   ***********************************************
// *****************************************************************************
Result CenterFinderTab::Setup(int32_t y, int32_t height)
{
  int32_t start_y = y + BORDER_W;

  // Fill all windows
  for(uint32_t i = 0u; i < grbl_comm.GetLimitedNumberOfAxis(NumberOf(dw_real)); i++)
  {
    // Real position
    dw_real[i].SetParams(BORDER_W + ((display_drv.GetScreenW() - BORDER_W * 4) / 3 + BORDER_W) * i, start_y + BORDER_W*2 + Font_10x18::GetInstance().GetCharH(), (display_drv.GetScreenW() - BORDER_W * 4) / 3, Font_10x18::GetInstance().GetCharH() + Font_6x8::GetInstance().GetCharH()*2 + BORDER_W, 7u, grbl_comm.GetReportUnitsPrecision());
    dw_real[i].SetBorder(BORDER_W / 2, COLOR_GREY);
    dw_real[i].SetBorderColor(COLOR_GREY, COLOR_RED);
    dw_real[i].SetDataFont(Font_10x18::GetInstance());
    dw_real[i].SetNumber(0);
    dw_real[i].SetUnits(grbl_comm.GetReportUnits(), DataWindow::BOTTOM_RIGHT, Font_6x8::GetInstance());
    dw_real[i].SetCallback(AppTask::GetCurrent());
    // Axis Name
    dw_real_name[i].SetParams(grbl_comm.GetAxisName(i), 0, 0, COLOR_WHITE, Font_10x18::GetInstance());
    dw_real_name[i].Move(dw_real[i].GetStartX() + (dw_real[i].GetWidth() - dw_real_name[i].GetWidth()) / 2, dw_real[i].GetStartY() - BORDER_W - dw_real_name[i].GetHeight());
  }
  // Set X and Y data window active
  dw_real[GrblComm::AXIS_X].SetActive(true);
  dw_real[GrblComm::AXIS_Y].SetActive(true);
  // Select both data window
  dw_real[GrblComm::AXIS_X].SetSelected(true);
  dw_real[GrblComm::AXIS_Y].SetSelected(true);

  // Buttons to select type of measurement
  inside_btn.SetParams("INSIDE", BORDER_W, dw_real[0].GetEndY() + BORDER_W, (display_drv.GetScreenW() - BORDER_W * 3) / 2, Font_8x12::GetInstance().GetCharH() * 5, true);
  outside_btn.SetParams("OUTSIDE", display_drv.GetScreenW() - inside_btn.GetWidth() - BORDER_W, inside_btn.GetStartY(), inside_btn.GetWidth(), inside_btn.GetHeight(), true);
  inside_btn.SetCallback(AppTask::GetCurrent());
  outside_btn.SetCallback(AppTask::GetCurrent());
  inside_btn.SetPressed(true);

  // Clearance
  dw_clearance.SetParams(BORDER_W, inside_btn.GetEndY() + BORDER_W, display_drv.GetScreenW() - BORDER_W*2, inside_btn.GetHeight(), 15u, grbl_comm.GetReportUnitsPrecision());
  dw_clearance.SetBorder(BORDER_W, COLOR_RED);
  dw_clearance.SetDataFont(Font_8x12::GetInstance(), 2u);
  dw_clearance.SetLimits(0, INT32_MAX);
  dw_clearance.SetNumber(0);
  dw_clearance.SetUnits(grbl_comm.GetReportUnits(), DataWindow::RIGHT);
  dw_clearance.SetCallback(AppTask::GetCurrent());
  dw_clearance.SetActive(true);
  // Radius caption
  dw_clearance_name.SetParams("CLEARANCE", dw_clearance.GetStartX() + BORDER_W*2, dw_clearance.GetStartY() + BORDER_W*2, COLOR_WHITE, Font_12x16::GetInstance());

  // Distance
  dw_distance.SetParams(BORDER_W, dw_clearance.GetEndY() + BORDER_W, display_drv.GetScreenW() - BORDER_W*2, inside_btn.GetHeight(), 15u, grbl_comm.GetReportUnitsPrecision());
  dw_distance.SetBorder(BORDER_W, COLOR_RED);
  dw_distance.SetDataFont(Font_8x12::GetInstance(), 2u);
  dw_distance.SetLimits(0, INT32_MAX);
  dw_distance.SetNumber(0);
  dw_distance.SetUnits(grbl_comm.GetReportUnits(), DataWindow::RIGHT);
  dw_distance.SetCallback(AppTask::GetCurrent());
  dw_distance.SetActive(true);
  // Radius caption
  dw_distance_name.SetParams("DISTANCE", dw_distance.GetStartX() + BORDER_W*2, dw_distance.GetStartY() + BORDER_W*2, COLOR_WHITE, Font_12x16::GetInstance());

  // Button for precise measurement
  precise_btn.SetParams("PRECISE", BORDER_W, dw_distance.GetEndY() + BORDER_W*2, Font_8x12::GetInstance().GetCharW() * 10, Font_8x12::GetInstance().GetCharH() * 5, true);
  precise_btn.SetCallback(AppTask::GetCurrent());
  // Default state from settings, Setup() isn't called on show so user's choice is kept
  precise_btn.SetPressed(NVM::GetInstance().GetValue(NVM::PROBE_PRECISE_DEFAULT));

  // For distance data
  for(uint32_t i = 0u; i < NumberOf(data_str); i++)
  {
    data_str[i].SetParams("", precise_btn.GetEndX() + BORDER_W*2, precise_btn.GetStartY() + Font_10x18::GetInstance().GetCharH() * i, COLOR_WHITE, Font_10x18::GetInstance());
  }

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Show   ****************************************************************
// *****************************************************************************
Result CenterFinderTab::Show()
{
  // Axis data
  for(uint32_t i = 0u; i < grbl_comm.GetLimitedNumberOfAxis(NumberOf(dw_real)); i++)
  {
    dw_real[i].Show(100);
    dw_real_name[i].Show(100);
  }

  // For measurement data
  for(uint32_t i = 0u; i < NumberOf(data_str); i++)
  {
    data_str[i].Show(100);
  }

  // Buttons to select type of measurement
  inside_btn.Show(100);
  outside_btn.Show(100);
  // Show button for precise measurement
  precise_btn.Show(100);

  // Option for outside probing
  if(outside_btn.GetPressed())
  {
    dw_clearance.Show(100);
    dw_clearance_name.Show(100);
    dw_distance.Show(100);
    dw_distance_name.Show(100);
  }

  // Set "Find Center" text to the Left Soft button
  Application::GetInstance().GetLeftButton().SetString("FIND CENTER");

  // Request offsets to show it
  grbl_comm.RequestOffsets();

  // Set encoder callback handler
  InputDrv::GetInstance().AddEncoderCallbackHandler(AppTask::GetCurrent(), reinterpret_cast<CallbackPtr>(ProcessEncoderCallback), this, enc_cble);

  // Enable or disable Find button
  if(dw_real[GrblComm::AXIS_X].IsSelected() || dw_real[GrblComm::AXIS_Y].IsSelected())
  {
    // Enable Left Soft button
    Application::GetInstance().GetLeftButton().Enable();
  }
  else
  {
    // Disable Left Soft button
    Application::GetInstance().GetLeftButton().Disable();
  }

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Hide   ****************************************************************
// *****************************************************************************
Result CenterFinderTab::Hide()
{
  // Stop the probing sequence. TimerExpired() isn't called for a hidden tab,
  // so the sequence can't continue anyway, but the state would survive and
  // resume mid-sequence - issuing probe and jog commands - when the user
  // returns to the tab. Screens can be hidden while probing by the settings
  // change handler, which bypasses DisableScreenChange().
  ResetProbeSequence();

  // Delete encoder callback handler
  InputDrv::GetInstance().DeleteEncoderCallbackHandler(enc_cble);

  // Axis data
  for(uint32_t i = 0u; i < NumberOf(dw_real); i++)
  {
    dw_real[i].Hide();
    dw_real_name[i].Hide();
  }

  // For measurement data
  for(uint32_t i = 0u; i < NumberOf(data_str); i++)
  {
    data_str[i].Hide();
  }

  // Buttons to select type of measurement
  inside_btn.Hide();
  outside_btn.Hide();
  // Hide button for precise measurement
  precise_btn.Hide();

  // Option for outside probing
  dw_clearance.Hide();
  dw_clearance_name.Hide();
  dw_distance.Hide();
  dw_distance_name.Hide();

  // Enable Left Soft button because we may disable it earlier
  Application::GetInstance().GetLeftButton().Enable();

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   TimerExpired function   ***********************************************
// *****************************************************************************
Result CenterFinderTab::TimerExpired(uint32_t interval)
{
  // Not for the return, for check probing result
  Result result = Result::RESULT_OK;

  // Update numbers with current position and position difference
  for(uint32_t i = 0u; i < grbl_comm.GetLimitedNumberOfAxis(NumberOf(dw_real)); i++)
  {
    dw_real[i].SetNumber(grbl_comm.GetAxisPosition(i));
  }

  // Error check - if state isn't IDLE or RUN, we should abort probing sequence
  if((grbl_comm.GetState() != GrblComm::IDLE) && (grbl_comm.GetState() != GrblComm::RUN) && (grbl_comm.GetState() != GrblComm::HOLD))
  {
    // We should abort probing sequence
    ResetProbeSequence();
  }

  // If we send command and this command executed successfully
  if(((cmd_id != 0) && (grbl_comm.GetCmdResult(cmd_id) == GrblComm::Status_OK) && (grbl_comm.IsStatusReceivedAfterCmd(cmd_id))) ||
     ((cmd_id == 0) && (state == PROBE_START)) ||
     ((cmd_id == 0) && (line_state == PROBE_LINE_START)))
  {
    // Check if command done executing
    if(grbl_comm.GetState() == GrblComm::IDLE)
    {
      // Iterations
      if(state == PROBE_START)
      {
        // For measurement data
        for(uint32_t i = 0u; i < NumberOf(data_str); i++)
        {
          data_str[i].SetString("");
        }
        // Restart line sequence
        line_state = PROBE_LINE_START;
        // Change state to measure X min
        state = dw_real[GrblComm::AXIS_X].IsSelected() ? PROBE_X_MIN : PROBE_Y_MIN;
      }
      else if(state == PROBE_X_MIN)
      {
        // If we done probing X min
        if(line_state == PROBE_LINE_CNT)
        {
          // Restart line sequence
          line_state = PROBE_LINE_START;
          // Change state to measure X max
          state = PROBE_X_MAX;
        }
        else
        {
          // Otherwise continue probing sequence for X min
          result = ProbeLineSequence(line_state, GrblComm::AXIS_X, -1, x_safe_pos, x_min_pos);
        }
      }
      else if(state == PROBE_X_MAX)
      {
        if(line_state == PROBE_LINE_CNT) // If we done probing X max
        {
          // Restart line sequence
          line_state = PROBE_LINE_START;
          // Change state
          state = dw_real[GrblComm::AXIS_Y].IsSelected() ? PROBE_Y_MIN : PROBE_DONE;
        }
        else
        {
          // If result is ready, calculate center and store it as safe position
          if(line_state == PROBE_LINE_RESULT_READY)
          {
            x_safe_pos = (x_min_pos + x_max_pos) / 2;
            x_distance = x_max_pos - x_min_pos;
            // For inside we need to add probe ball tip diameter
            if(inside_btn.GetPressed())
            {
              x_distance += grbl_comm.ConvertMetricToUnits(NVM::GetInstance().GetValue(NVM::PROBE_BALL_TIP));
            }
            else // For outside we have to subtract probe ball tip diameter
            {
              x_distance -= grbl_comm.ConvertMetricToUnits(NVM::GetInstance().GetValue(NVM::PROBE_BALL_TIP));
            }
            // For the second iteration, we have to find difference
            if(iteration == PROBE_ITERATION_SECOND)
            {
              x_safe_pos = (x_first_iteration_pos + x_safe_pos) / 2;
            }
            else // For the first iteration save x_safe_pos
            {
              x_first_iteration_pos = x_safe_pos;
            }
            // Update X measurement string
            char tmp_x[13u] = {0};
            data_str[0u].SetString(data_str_buf[0u], NumberOf(data_str_buf[0u]), "Dx: %s %s", grbl_comm.ValueToStringWithReportScaler(tmp_x, NumberOf(tmp_x), x_distance), grbl_comm.GetReportUnits());
          }
          // Otherwise continue probing sequence for X max
          result = ProbeLineSequence(line_state, GrblComm::AXIS_X, +1, x_safe_pos, x_max_pos);
        }
      }
      else if(state == PROBE_Y_MIN)
      {
        // If we done probing X max
        if(line_state == PROBE_LINE_CNT)
        {
          // Restart line sequence
          line_state = PROBE_LINE_START;
          // Change state to measure Y max
          state = PROBE_Y_MAX;
        }
        else
        {
          // Otherwise continue probing sequence for Y min
          result = ProbeLineSequence(line_state, GrblComm::AXIS_Y, -1, y_safe_pos, y_min_pos);
        }
      }
      else if(state == PROBE_Y_MAX)
      {
        // If we done probing X max
        if(line_state == PROBE_LINE_CNT)
        {
          // Done probing
          state = PROBE_DONE;
        }
        else
        {
          // If result is ready, calculate center and store it as safe position
          if(line_state == PROBE_LINE_RESULT_READY)
          {
            y_safe_pos = (y_min_pos + y_max_pos) / 2;
            y_distance = y_max_pos - y_min_pos;
            // For inside we need to add probe ball tip diameter
            if(inside_btn.GetPressed())
            {
              y_distance += grbl_comm.ConvertMetricToUnits(NVM::GetInstance().GetValue(NVM::PROBE_BALL_TIP));
            }
            else // For outside we have to subtract probe ball tip diameter
            {
              y_distance -= grbl_comm.ConvertMetricToUnits(NVM::GetInstance().GetValue(NVM::PROBE_BALL_TIP));
            }
            // For the second iteration, we have to find difference
            if(iteration == PROBE_ITERATION_SECOND)
            {
              y_safe_pos = (y_first_iteration_pos + y_safe_pos) / 2;
            }
            else // For the first iteration save x_safe_pos
            {
              y_first_iteration_pos = y_safe_pos;
            }
            // Update Y measurement string
            char tmp_y[13u] = {0};
            data_str[1u].SetString(data_str_buf[1u], NumberOf(data_str_buf[1u]), "Dy: %s %s", grbl_comm.ValueToStringWithReportScaler(tmp_y, NumberOf(tmp_y), y_distance), grbl_comm.GetReportUnits());

            // Update measurement deviation string
            if(dw_real[GrblComm::AXIS_X].IsSelected())
            {
              distance_diviation = abs(x_distance - y_distance);
              char tmp_d[13u] = {0};
              data_str[2u].SetString(data_str_buf[2u], NumberOf(data_str_buf[2u]), "Dd: %s %s", grbl_comm.ValueToStringWithReportScaler(tmp_d, NumberOf(tmp_d), distance_diviation), grbl_comm.GetReportUnits());
            }
          }
          // Otherwise continue probing sequence for Y max
          result = ProbeLineSequence(line_state, GrblComm::AXIS_Y, +1, y_safe_pos, y_max_pos);
        }
      }
      else if(state == PROBE_DONE)
      {
        // First iteration of precise measurement done: probe has to be turned 180 degrees
        if(precise_btn.GetPressed() && (iteration == PROBE_ITERATION_FIRST))
        {
          if(ProbeScr::GetInstance().IsAutoTurn())
          {
            // Turn probe, second iteration starts when it is done
            result = ProbeScr::GetInstance().TurnProbe(+1, cmd_id);
            // Set iteration to wait for turn
            iteration = PROBE_ITERATION_TURN;
          }
          else
          {
            // Set Message Box parameters and callback
            msg_box.Setup("Action needed", "Turn probe 180 degrees\nand press continue");
            // Show message box with request
            msg_box.Show(10000u);
            // Set iteration to prevent entering this again
            iteration = PROBE_ITERATION_MSGBOX_SHOW;
          }
        }
        // Probe turned - start second iteration
        else if(iteration == PROBE_ITERATION_TURN)
        {
          state = PROBE_START;
          line_state = PROBE_LINE_START;
          iteration = PROBE_ITERATION_SECOND;
        }
        // Waiting for user to turn the probe
        else if(iteration == PROBE_ITERATION_MSGBOX_SHOW)
        {
          ; // Message box callback continues the sequence
        }
        // Turn probe back, otherwise repeated measurements wrap cable around spindle
        else if((iteration == PROBE_ITERATION_SECOND) && ProbeScr::GetInstance().IsAutoTurn())
        {
          result = ProbeScr::GetInstance().TurnProbe(-1, cmd_id);
          // Sequence is reset after turn is done
          iteration = PROBE_ITERATION_TURN_BACK;
        }
        else
        {
          // Done probing
          ResetProbeSequence();
        }
      }
      else
      {
        ; // Do nothing - MISRA rule
      }
    }
  }
  // Error check - if command was sent, but not accepted by controller TODO: do we need this?
  else if(cmd_id && (grbl_comm.GetCmdResult(cmd_id) != GrblComm::Status_Cmd_Not_Executed_Yet) && (grbl_comm.GetCmdResult(cmd_id) != GrblComm::Status_OK))
  {
    // Set error to stop sequence
    result = Result::ERR_CANNOT_EXECUTE;
  }
  else
  {
    ; // Do nothing - MISRA rule
  }

  if(result.IsBad())
  {
    // Send Stop command
    grbl_comm.Stop();
    // Stop probing
    ResetProbeSequence();
  }

  // Return ok - we don't check semaphore give error, because we don't need to.
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   ProcessCallback function   ********************************************
// *****************************************************************************
Result CenterFinderTab::ProcessCallback(const void* ptr)
{
  // Change anything only if probing isn't started
  if(state == PROBE_CNT)
  {
    // We can start probing only in IDLE state and if probing isn't started yet
    // Check button
    if(ptr == &Application::GetInstance().GetLeftButton())
    {
      if(grbl_comm.GetState() == GrblComm::IDLE)
      {
        // Start probing only if at least one data window is selected
        if(dw_real[GrblComm::AXIS_X].IsSelected() || dw_real[GrblComm::AXIS_Y].IsSelected())
        {
          // For outside probing distance and clearance must be set, otherwise
          // sequence is degenerate: zero dive and zero travel produces blind
          // horizontal probe above the workpiece.
          if(outside_btn.GetPressed() && ((dw_distance.GetNumber() <= 0) || (dw_clearance.GetNumber() <= 0)))
          {
            // Show message box with an error
            msg_box.Setup("Error", "DISTANCE and CLEARANCE\nmust be set for\noutside probing");
            // Show message box
            msg_box.Show(10000u);
          }
          else
          {
            // Start probe sequence
            state = PROBE_START;
            line_state = PROBE_LINE_START;
            iteration = PROBE_ITERATION_FIRST;
            // Disable screen change
            ProbeScr::GetInstance().DisableScreenChange();
          }
        }
      }
    }
    // X data window
    else if(ptr == &dw_real[GrblComm::AXIS_X])
    {
      dw_real[GrblComm::AXIS_X].SetSelected(!dw_real[GrblComm::AXIS_X].IsSelected());
    }
    // Y data window
    else if(ptr == &dw_real[GrblComm::AXIS_Y])
    {
      dw_real[GrblComm::AXIS_Y].SetSelected(!dw_real[GrblComm::AXIS_Y].IsSelected());
    }
    // Inside button
    else if(ptr == &inside_btn)
    {
      inside_btn.SetPressed(true);
      outside_btn.SetPressed(false);
      // Option for outside probing
      dw_clearance.Hide();
      dw_clearance_name.Hide();
      dw_distance.Hide();
      dw_distance_name.Hide();
    }
    // Outside button
    else if(ptr == &outside_btn)
    {
      outside_btn.SetPressed(true);
      inside_btn.SetPressed(false);
      // Option for outside probing
      dw_clearance.Show(100);
      dw_clearance_name.Show(100);
      dw_distance.Show(100);
      dw_distance_name.Show(100);
    }
    // Distance data window
    else if(ptr == &dw_distance)
    {
      dw_distance.SetSelected(true);
      dw_clearance.SetSelected(false);
    }
    // Clearance data window
    else if(ptr == &dw_clearance)
    {
      dw_clearance.SetSelected(true);
      dw_distance.SetSelected(false);
    }
    // Precise button
    else if(ptr == &precise_btn)
    {
      precise_btn.SetPressed(!precise_btn.GetPressed());
    }
    else
    {
      ; // Do nothing - MISRA rule
    }

    // Enable or disable Find button
    if(dw_real[GrblComm::AXIS_X].IsSelected() || dw_real[GrblComm::AXIS_Y].IsSelected())
    {
      // Enable Left Soft button
      Application::GetInstance().GetLeftButton().Enable();
    }
    else
    {
      // Disable Left Soft button
      Application::GetInstance().GetLeftButton().Disable();
    }
  }
  else
  {
    if(ptr == &msg_box)
    {
      // If "Ok" button pressed and we in correct iteration state
      if((msg_box.GetResult() == Result::RESULT_OK) && (iteration == PROBE_ITERATION_MSGBOX_SHOW))
      {
        // Start probe sequence
        state = PROBE_START;
        line_state = PROBE_LINE_START;
        iteration = PROBE_ITERATION_SECOND;
      }
      else // Cancel button pressed
      {
        // Stop probing
        ResetProbeSequence();
      }
    }
  }

  // Always good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Private: ResetProbeSequence function   ********************************
// *****************************************************************************
void CenterFinderTab::ResetProbeSequence()
{
  // Clear state
  state = PROBE_CNT;
  // Clear line state
  line_state = PROBE_LINE_CNT;
  // Clear precise iteration flag
  iteration = PROBE_ITERATION_CNT;
  // Clear CMD ID
  cmd_id = 0u;
  // Enable screen change
  ProbeScr::GetInstance().EnableScreenChange();
}

// *****************************************************************************
// ***   Private: ProcessEncoderCallback function   ****************************
// *****************************************************************************
Result CenterFinderTab::ProcessEncoderCallback(CenterFinderTab* obj_ptr, void* ptr)
{
  Result result = Result::ERR_NULL_PTR;

  // Check pointer
  if(obj_ptr != nullptr)
  {
    // Cast pointer to "this". Since we can't use non-static members as callback,
    // we have to provide pinter to object.
    CenterFinderTab& ths = *obj_ptr;
    // Cast pointer itself to integer value
    int32_t enc_val = (int32_t)ptr;

    // Process it. Change anything only if probing isn't started: the probing
    // sequence reads these windows at every step, so a change mid-sequence
    // would corrupt already calculated motion targets.
    if((enc_val != 0) && (ths.state == PROBE_CNT))
    {
      // Change clearance
      if(ths.dw_clearance.IsShow() && ths.dw_clearance.IsSelected())
      {
        ths.dw_clearance.SetNumber(ths.dw_clearance.GetNumber() + enc_val * (ths.grbl_comm.IsMetric() ? 100 : 10));
      }
      // Change distance
      if(ths.dw_distance.IsShow() && ths.dw_distance.IsSelected())
      {
        ths.dw_distance.SetNumber(ths.dw_distance.GetNumber() + enc_val * (ths.grbl_comm.IsMetric() ? 100 : 10));
      }
    }
    // Set ok result
    result = Result::RESULT_OK;
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   ProbeLineSequence function   ******************************************
// *****************************************************************************
Result CenterFinderTab::ProbeLineSequence(probe_line_state_t& state, uint8_t axis, int32_t dir, int32_t& safe_pos, int32_t& measured_pos)
{
  Result result = Result::RESULT_OK;

  if(inside_btn.GetPressed())
  {
    result = ProbeInsideLineSequence(state, axis, dir, safe_pos, measured_pos);
  }
  else
  {
    result = ProbeOutsideLineSequence(state, axis, dir, dw_distance.GetNumber(), dw_clearance.GetNumber(), safe_pos, measured_pos);
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   ProbeInsideLineSequence function   ************************************
// *****************************************************************************
Result CenterFinderTab::ProbeInsideLineSequence(probe_line_state_t& state, uint8_t axis, int32_t dir, int32_t& safe_pos, int32_t& measured_pos)
{
  Result result = Result::RESULT_OK;

  // Iterations
  if(state == PROBE_LINE_START)
  {
    // Absolute mode necessary for probing, otherwise probe can be screwed up
    grbl_comm.SetAbsoluteMode();
    // Get current axis position to return probe back after probing
    safe_pos = grbl_comm.GetAxisMachinePosition(axis);
    // Try to probe axis +/- 1 meter at search feed
    result = grbl_comm.ProbeAxisTowardWorkpiece(axis, grbl_comm.GetAxisPosition(axis) + (grbl_comm.ConvertMetricToUnits(1000000) * dir), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_SEARCH_FEED)), cmd_id);
    // Set next state
    state = PROBE_LINE_FAST;
  }
  else if(state == PROBE_LINE_FAST)
  {
    // Check the report for our probe command was received and the probe
    // contacted the workpiece: a lost or garbled [PRB:...] report on the
    // noisy UART otherwise leaves the PREVIOUS probe position in the getter
    // and the sequence would silently continue against a wrong coordinate.
    if(!grbl_comm.IsProbeDataReceived() || !grbl_comm.IsProbeSucceed())
    {
      result = Result::ERR_CANNOT_EXECUTE;
    }
    else
    {
      // Get probe axis position
      measured_pos = grbl_comm.GetProbeMachinePosition(axis);
      // Move away from workpiece at search feed
      result = grbl_comm.ProbeAxisAwayFromWorkpiece(axis, safe_pos - grbl_comm.GetAxisMachinePosition(axis), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_SEARCH_FEED)), cmd_id, false);
      // Set next state
      state = PROBE_LINE_FAST_RETURN;
    }
  }
  else if(state == PROBE_LINE_FAST_RETURN)
  {
    // Try to probe axis at measured position +/- 1 mm at lock feed
    result = grbl_comm.ProbeAxisTowardWorkpiece(axis, measured_pos + (grbl_comm.ConvertMetricToUnits(1000) * dir) - grbl_comm.GetAxisMachinePosition(axis), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_LOCK_FEED)), cmd_id, true, false);
    // Set next state
    state = PROBE_LINE_SLOW;
  }
  else if(state == PROBE_LINE_SLOW)
  {
    // Check the report for our probe command - see PROBE_LINE_FAST above
    if(!grbl_comm.IsProbeDataReceived() || !grbl_comm.IsProbeSucceed())
    {
      result = Result::ERR_CANNOT_EXECUTE;
    }
    else
    {
      // Get probe axis position
      measured_pos = grbl_comm.GetProbeMachinePosition(axis);
      // Set result ready state
      state = PROBE_LINE_RESULT_READY;
    }
  }
  else if(state == PROBE_LINE_RESULT_READY)
  {
    // Rapid move axis to the point before probing
    result = grbl_comm.MoveAxisInMachineCoodinates(axis, safe_pos, 0u, cmd_id);
    // Return after axis probing
    state = PROBE_LINE_SLOW_RETURN;
  }
  else if(state == PROBE_LINE_SLOW_RETURN)
  {
    // Probe max state - done sequence
    state = PROBE_LINE_CNT;
  }
  else
  {
    ; // Should never get there
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   ProbeOutsideLineSequence function   ***********************************
// *****************************************************************************
Result CenterFinderTab::ProbeOutsideLineSequence(probe_line_state_t& state, uint8_t axis, int32_t dir, int32_t len, int32_t dive, int32_t& safe_pos, int32_t& measured_pos)
{
  Result result = Result::RESULT_OK;

  // ***************************************************************************
  // *** Move line to start position *******************************************
  // ***************************************************************************
  if(state == PROBE_LINE_START)
  {
    // Absolute mode necessary for probing, otherwise probe can be screwed up
    grbl_comm.SetAbsoluteMode();
    // Get current axis positions to return probe back after probing
    safe_pos = grbl_comm.GetAxisMachinePosition(axis);
    z_safe_pos = grbl_comm.GetAxisMachinePosition(GrblComm::AXIS_Z);
    // Clear error flag
    line_error = false;
    // Rapid move axis to the dive point
    result = grbl_comm.MoveAxisInMachineCoodinates(axis, safe_pos + len * dir, 0u, cmd_id);
    // Set next state
    state = PROBE_LINE_MOVE;
  }
  // ***************************************************************************
  // *** Dive probe to measurement *********************************************
  // ***************************************************************************
  else if(state == PROBE_LINE_MOVE)
  {
    // Dive before probing. We use probing command to avoid probe damage if distance is incorrect.
    result = grbl_comm.ProbeAxisTowardWorkpiece(GrblComm::AXIS_Z, z_safe_pos - dive - grbl_comm.GetAxisMachinePosition(GrblComm::AXIS_Z), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_SEARCH_FEED)), cmd_id, false, false);
    // Set next state
    state = PROBE_LINE_DIVE;
  }
  // ***************************************************************************
  // *** Start fast measurement toward workpiece *******************************
  // ***************************************************************************
  else if(state == PROBE_LINE_DIVE)
  {
    // Check if probe reached dive depth: axis position should be within allowed
    // tolerance and probe shouldn't be triggered. If machine not precise enough,
    // actual position can be slightly different that requested one and strict
    // check will fail. To mitigate that, position tolerance can be set in
    // settings.
    if( (abs(grbl_comm.GetAxisMachinePosition(GrblComm::AXIS_Z) - (z_safe_pos - dive)) > grbl_comm.ConvertMetricToUnits(NVM::GetInstance().GetValue(NVM::PROBE_POS_DEVIATION))) ||
        (grbl_comm.IsProbeTriggered() == true) )
    {
      // Set error flag - we need report it at the end of the sequence
      line_error = true;
      // Error - probe isn't reached requested depth. Lift the probe and return.
      result = grbl_comm.MoveAxisInMachineCoodinates(GrblComm::AXIS_Z, z_safe_pos, 0u, cmd_id);
      // Skip probing sequence
      state = PROBE_LINE_ASCEND;
    }
    else
    {
      // Try to probe axis +/- 1 meter at search feed
      result = grbl_comm.ProbeAxisTowardWorkpiece(axis, grbl_comm.GetAxisPosition(axis) + (grbl_comm.ConvertMetricToUnits(1000000) * (-dir)), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_SEARCH_FEED)), cmd_id);
      // Set next state
      state = PROBE_LINE_FAST;
    }
  }
  // ***************************************************************************
  // *** Return after fast measurement toward workpiece ************************
  // ***************************************************************************
  else if(state == PROBE_LINE_FAST)
  {
    // Check the report for our probe command was received and the probe
    // contacted the workpiece: a lost or garbled [PRB:...] report on the
    // noisy UART otherwise leaves the PREVIOUS probe position in the getter
    // and the sequence would silently continue against a wrong coordinate.
    if(!grbl_comm.IsProbeDataReceived() || !grbl_comm.IsProbeSucceed())
    {
      result = Result::ERR_CANNOT_EXECUTE;
    }
    else
    {
      // Get probe axis position
      measured_pos = grbl_comm.GetProbeMachinePosition(axis);
      // Move away from workpiece at search feed
      result = grbl_comm.ProbeAxisAwayFromWorkpiece(axis, safe_pos + len * dir - grbl_comm.GetAxisMachinePosition(axis), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_SEARCH_FEED)), cmd_id, false);
      // Set next state
      state = PROBE_LINE_FAST_RETURN;
    }
  }
  // ***************************************************************************
  // *** Start slow measurement toward workpiece *******************************
  // ***************************************************************************
  else if(state == PROBE_LINE_FAST_RETURN)
  {
    // Try to probe axis at measured position +/- 1 mm at lock feed
    result = grbl_comm.ProbeAxisTowardWorkpiece(axis, measured_pos + (grbl_comm.ConvertMetricToUnits(1000) * (-dir)) - grbl_comm.GetAxisMachinePosition(axis), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_LOCK_FEED)), cmd_id, true, false);
    // Set next state
    state = PROBE_LINE_SLOW;
  }
  // ***************************************************************************
  // *** Block to allow recalculate safe position  *****************************
  // ***************************************************************************
  else if(state == PROBE_LINE_SLOW)
  {
    // Check the report for our probe command - see PROBE_LINE_FAST above
    if(!grbl_comm.IsProbeDataReceived() || !grbl_comm.IsProbeSucceed())
    {
      result = Result::ERR_CANNOT_EXECUTE;
    }
    else
    {
      // Get probe axis position
      measured_pos = grbl_comm.GetProbeMachinePosition(axis);
      // Set result ready state
      state = PROBE_LINE_RESULT_READY;
    }
  }
  // ***************************************************************************
  // *** Return after slow measurement toward workpiece ************************
  // ***************************************************************************
  else if(state == PROBE_LINE_RESULT_READY)
  {
    // Rapid move axis to the point before probing
    result = grbl_comm.MoveAxisInMachineCoodinates(axis, safe_pos + len * dir, 0u, cmd_id);
    // Return after axis probing
    state = PROBE_LINE_SLOW_RETURN;
  }
  // ***************************************************************************
  // *** Ascend to save Z position *********************************************
  // ***************************************************************************
  else if(state == PROBE_LINE_SLOW_RETURN)
  {
    // Rapid ascend Z axis
    result = grbl_comm.MoveAxisInMachineCoodinates(GrblComm::AXIS_Z, z_safe_pos, 0u, cmd_id);
    // Current state
    state = PROBE_LINE_ASCEND;
  }
  // ***************************************************************************
  // *** Return to save position ***********************************************
  // ***************************************************************************
  else if(state == PROBE_LINE_ASCEND)
  {
    // Check if we actually lifted Z axis: axis position should be within allowed
    // tolerance. If machine not precise enough, actual position can be slightly
    // different that requested one and strict check will fail. To mitigate that,
    // position tolerance can be set in settings.
    if(abs(z_safe_pos - grbl_comm.GetAxisMachinePosition(GrblComm::AXIS_Z)) <= grbl_comm.ConvertMetricToUnits(NVM::GetInstance().GetValue(NVM::PROBE_POS_DEVIATION)))
    {
      // Rapid move axis to the point before probing
      result = grbl_comm.MoveAxisInMachineCoodinates(axis, safe_pos, 0u, cmd_id);
    }
    else
    {
      // We didn't lifted Z by some reason
      result = Result::ERR_CANNOT_EXECUTE;
    }
    // Probe max state - done sequence
    state = PROBE_LINE_RETURN;
  }
  // ***************************************************************************
  // *** End of sequence *******************************************************
  // ***************************************************************************
  else if(state == PROBE_LINE_RETURN)
  {
    // Set error
    if(line_error)
    {
      result = Result::ERR_CANNOT_EXECUTE;
    }
    // Probe max state - done sequence
    state = PROBE_LINE_CNT;
  }
  else
  {
    ; // Should never get there
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   CenterFinderTab: Private constructor   ********************************
// *****************************************************************************
CenterFinderTab::CenterFinderTab() : msg_box(Application::GetInstance().GetMsgBox()) {};

// *****************************************************************************
// *****************************************************************************
// ***   EDGE FINDER TAB   *****************************************************
// *****************************************************************************
// *****************************************************************************

// *****************************************************************************
// ***   Get Instance   ********************************************************
// *****************************************************************************
EdgeFinderTab& EdgeFinderTab::GetInstance()
{
  static EdgeFinderTab edge_finder_tab;
  return edge_finder_tab;
}

// *****************************************************************************
// ***   EdgeFinderTab Setup   *************************************************
// *****************************************************************************
Result EdgeFinderTab::Setup(int32_t y, int32_t height)
{
  int32_t start_y = y + BORDER_W;

  // Fill all windows
  for(uint32_t i = 0u; i < grbl_comm.GetLimitedNumberOfAxis(NumberOf(dw_real)); i++)
  {
    // Real position
    dw_real[i].SetParams(BORDER_W + ((display_drv.GetScreenW() - BORDER_W * 4) / 3 + BORDER_W) * i, start_y + BORDER_W*2 + Font_10x18::GetInstance().GetCharH(), (display_drv.GetScreenW() - BORDER_W * 4) / 3, Font_10x18::GetInstance().GetCharH() + Font_6x8::GetInstance().GetCharH()*2 + BORDER_W, 7u, grbl_comm.GetReportUnitsPrecision());
    dw_real[i].SetBorder(BORDER_W / 2, COLOR_GREY);
    dw_real[i].SetBorderColor(COLOR_GREY, COLOR_RED);
    dw_real[i].SetDataFont(Font_10x18::GetInstance());
    dw_real[i].SetNumber(0);
    dw_real[i].SetUnits(grbl_comm.GetReportUnits(), DataWindow::BOTTOM_RIGHT, Font_6x8::GetInstance());
    dw_real[i].SetCallback(AppTask::GetCurrent());
    dw_real[i].SetActive(true);
    dw_real[i].SetSelected(false);
    // Axis Name
    dw_real_name[i].SetParams(grbl_comm.GetAxisName(i), 0, 0, COLOR_WHITE, Font_10x18::GetInstance());
    dw_real_name[i].Move(dw_real[i].GetStartX() + (dw_real[i].GetWidth() - dw_real_name[i].GetWidth()) / 2, dw_real[i].GetStartY() - BORDER_W - dw_real_name[i].GetHeight());
  }
  // Select X data window
  dw_real[GrblComm::AXIS_X].SetSelected(true);

  // Buttons to select type of measurement
  minus_btn.SetParams("-", BORDER_W, dw_real[0].GetEndY() + BORDER_W, (display_drv.GetScreenW() - BORDER_W * 3) / 2, Font_8x12::GetInstance().GetCharH() * 5, true);
  plus_btn.SetParams("+", display_drv.GetScreenW() - minus_btn.GetWidth() - BORDER_W, minus_btn.GetStartY(), minus_btn.GetWidth(), minus_btn.GetHeight(), true);
  minus_btn.SetCallback(AppTask::GetCurrent());
  plus_btn.SetCallback(AppTask::GetCurrent());
  minus_btn.SetPressed(true);

  // Clearance
  dw_clearance.SetParams(BORDER_W, minus_btn.GetEndY() + BORDER_W, display_drv.GetScreenW() - BORDER_W*2, minus_btn.GetHeight(), 15u, grbl_comm.GetReportUnitsPrecision());
  dw_clearance.SetBorder(BORDER_W, COLOR_RED);
  dw_clearance.SetDataFont(Font_8x12::GetInstance(), 2u);
  dw_clearance.SetLimits(0, INT32_MAX);
  dw_clearance.SetNumber(grbl_comm.ConvertMetricToUnits(5000)); // 5 mm default
  dw_clearance.SetUnits(grbl_comm.GetReportUnits(), DataWindow::RIGHT);
  dw_clearance.SetCallback(AppTask::GetCurrent());
  dw_clearance.SetActive(true);
  // Radius caption
  dw_clearance_name.SetParams("CLEARANCE", dw_clearance.GetStartX() + BORDER_W*2, dw_clearance.GetStartY() + BORDER_W*2, COLOR_WHITE, Font_12x16::GetInstance());

  // Tip diameter: information only, tip diameter is changed in Settings -> Probe -> Ball tip
  dw_tip_diameter.SetParams(BORDER_W, dw_clearance.GetEndY() + BORDER_W, display_drv.GetScreenW() - BORDER_W*2, minus_btn.GetHeight(), 15u, grbl_comm.GetReportUnitsPrecision());
  dw_tip_diameter.SetBorder(BORDER_W, COLOR_GREY);
  dw_tip_diameter.SetDataFont(Font_8x12::GetInstance(), 2u);
  dw_tip_diameter.SetLimits(0, INT32_MAX);
  dw_tip_diameter.SetNumber(grbl_comm.ConvertMetricToUnits(NVM::GetInstance().GetValue(NVM::PROBE_BALL_TIP)));
  dw_tip_diameter.SetUnits(grbl_comm.GetReportUnits(), DataWindow::RIGHT);
  // Radius caption
  dw_tip_diameter_name.SetParams("TIP DIAMETER", dw_tip_diameter.GetStartX() + BORDER_W*2, dw_tip_diameter.GetStartY() + BORDER_W*2, COLOR_WHITE, Font_12x16::GetInstance());

  // Button for precise measurement
  precise_btn.SetParams("PRECISE", BORDER_W, dw_tip_diameter.GetEndY() + BORDER_W*2, Font_8x12::GetInstance().GetCharW() * 10, Font_8x12::GetInstance().GetCharH() * 5, true);
  precise_btn.SetCallback(AppTask::GetCurrent());
  // Default state of precise measurement - see CenterFinderTab::Setup()
  precise_btn.SetPressed(NVM::GetInstance().GetValue(NVM::PROBE_PRECISE_DEFAULT));

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Show   ****************************************************************
// *****************************************************************************
Result EdgeFinderTab::Show()
{
  // Axis data
  for(uint32_t i = 0u; i < grbl_comm.GetLimitedNumberOfAxis(NumberOf(dw_real)); i++)
  {
    dw_real[i].Show(100);
    dw_real_name[i].Show(100);
  }

  // Buttons to select type of measurement
  minus_btn.Show(100);
  plus_btn.Show(100);

  // Buttons to enable/disable measurement
  precise_btn.Show(100);

  // Clearance window
  dw_clearance.Show(100);
  dw_clearance_name.Show(100);
  // Tip diameter window
  dw_tip_diameter.SetNumber(grbl_comm.ConvertMetricToUnits(NVM::GetInstance().GetValue(NVM::PROBE_BALL_TIP)));
  dw_tip_diameter.Show(100);
  dw_tip_diameter_name.Show(100);

  // Set "Find Edge" text to the Left Soft button
  Application::GetInstance().GetLeftButton().SetString("FIND EDGE");

  // Request offsets to show it
  grbl_comm.RequestOffsets();

  // Set encoder callback handler
  InputDrv::GetInstance().AddEncoderCallbackHandler(AppTask::GetCurrent(), reinterpret_cast<CallbackPtr>(ProcessEncoderCallback), this, enc_cble);

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Hide   ****************************************************************
// *****************************************************************************
Result EdgeFinderTab::Hide()
{
  // Stop the probing sequence - see CenterFinderTab::Hide()
  ResetProbeSequence();

  // Delete encoder callback handler
  InputDrv::GetInstance().DeleteEncoderCallbackHandler(enc_cble);

  // Axis data
  for(uint32_t i = 0u; i < grbl_comm.GetLimitedNumberOfAxis(NumberOf(dw_real)); i++)
  {
    dw_real[i].Hide();
    dw_real_name[i].Hide();
  }

  // Buttons to select type of measurement
  minus_btn.Hide();
  plus_btn.Hide();

  // Buttons to enable/disable measurement
  precise_btn.Hide();

  // Option for outside probing
  dw_clearance.Hide();
  dw_clearance_name.Hide();
  dw_tip_diameter.Hide();
  dw_tip_diameter_name.Hide();

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   TimerExpired function   ***********************************************
// *****************************************************************************
Result EdgeFinderTab::TimerExpired(uint32_t interval)
{
  // Not for the return, for check probing result
  Result result = Result::RESULT_OK;

  // Update numbers with current position and position difference
  for(uint32_t i = 0u; i < grbl_comm.GetLimitedNumberOfAxis(NumberOf(dw_real)); i++)
  {
    dw_real[i].SetNumber(grbl_comm.GetAxisPosition(i));
  }

  // Error check - if state isn't IDLE or RUN
  if((grbl_comm.GetState() != GrblComm::IDLE) && (grbl_comm.GetState() != GrblComm::RUN) && (grbl_comm.GetState() != GrblComm::HOLD))
  {
    // We should abort probing sequence
    ResetProbeSequence();
  }

  // If we send command and this command executed successfully
  if(((cmd_id != 0) && (grbl_comm.GetCmdResult(cmd_id) == GrblComm::Status_OK) && (grbl_comm.IsStatusReceivedAfterCmd(cmd_id))) ||
     ((cmd_id == 0) && (state == PROBE_START)))
  {
    // Check if command done executing
    if(grbl_comm.GetState() == GrblComm::IDLE)
    {
      // Iterations
      if(state == PROBE_START)
      {
        // Set probing axis
        axis = dw_real[GrblComm::AXIS_X].IsSelected() ? GrblComm::AXIS_X : (dw_real[GrblComm::AXIS_Y].IsSelected() ? GrblComm::AXIS_Y : GrblComm::AXIS_Z);
        // If minus button pressed - direction is negative, otherwise positive
        dir = minus_btn.GetPressed() ? -1 : +1; // TODO: Z axis can be probed only to - direction
        // Absolute mode necessary for probing, otherwise probe can be screwed up
        grbl_comm.SetAbsoluteMode();
        // Get current axis position to return probe back after probing
        safe_pos = grbl_comm.GetAxisMachinePosition(axis);
        // Try to probe axis +/- 1 meter at search feed
        result = grbl_comm.ProbeAxisTowardWorkpiece(axis, grbl_comm.GetAxisPosition(axis) + (grbl_comm.ConvertMetricToUnits(1000000) * dir), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_SEARCH_FEED)), cmd_id);
        // Set next state
        state = PROBE_FAST;
      }
      else if(state == PROBE_FAST)
      {
        // Check the report for our probe command was received and the probe
        // contacted the workpiece: a lost or garbled [PRB:...] report on the
        // noisy UART otherwise leaves the PREVIOUS probe position in the
        // getter and the sequence would silently continue against a wrong
        // coordinate.
        if(!grbl_comm.IsProbeDataReceived() || !grbl_comm.IsProbeSucceed())
        {
          result = Result::ERR_CANNOT_EXECUTE;
        }
        else
        {
          // Get probe axis position
          measured_pos = grbl_comm.GetProbeMachinePosition(axis);
          // Move away from workpiece at search feed
          result = grbl_comm.ProbeAxisAwayFromWorkpiece(axis, safe_pos - grbl_comm.GetAxisMachinePosition(axis), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_SEARCH_FEED)), cmd_id, false);
          // Set next state
          state = PROBE_FAST_RETURN;
        }
      }
      else if(state == PROBE_FAST_RETURN)
      {
        // Try to probe axis at measured position +/- 1 mm at lock feed
        result = grbl_comm.ProbeAxisTowardWorkpiece(axis, measured_pos + (grbl_comm.ConvertMetricToUnits(1000) * dir) - grbl_comm.GetAxisMachinePosition(axis), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_LOCK_FEED)), cmd_id, true, false);
        // Set next state
        state = PROBE_SLOW;
      }
      else if(state == PROBE_SLOW)
      {
        // Check the report for our probe command - see PROBE_FAST above
        if(!grbl_comm.IsProbeDataReceived() || !grbl_comm.IsProbeSucceed())
        {
          result = Result::ERR_CANNOT_EXECUTE;
        }
        else
        {
          // Get probe axis position
          measured_pos = grbl_comm.GetProbeMachinePosition(axis);
          // Save position for first iteration
          if(iteration == PROBE_ITERATION_SECOND)
          {
            measured_pos = (first_iteration_measured_pos + measured_pos) / 2;
          }
          else
          {
            first_iteration_measured_pos = measured_pos;
          }
          // Move away from workpiece at search feed
          result = grbl_comm.ProbeAxisAwayFromWorkpiece(axis, safe_pos - grbl_comm.GetAxisMachinePosition(axis), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_SEARCH_FEED)), cmd_id, false);
          // Return after axis probing
          state = PROBE_SLOW_RETURN;
        }
      }
      // ***********************************************************************
      // *** Ascend to save Z position *****************************************
      // ***********************************************************************
      else if(state == PROBE_SLOW_RETURN)
      {
        if(!precise_btn.GetPressed() || (axis == GrblComm::AXIS_Z) || (iteration == PROBE_ITERATION_SECOND))
        {
          // For Z axis we need lift Z axis precisely Clearance from measured position
          // and we don't need move axis after that, so we need to skip next step
          if(axis == GrblComm::AXIS_Z)
          {
            // Rapid ascend Z axis
            result = grbl_comm.MoveAxisInMachineCoodinates(GrblComm::AXIS_Z, measured_pos + dw_clearance.GetNumber(), 0u, cmd_id);
            // Skip next step
            state = PROBE_RETURN;
          }
          else
          {
            // Rapid ascend Z axis
            result = grbl_comm.MoveAxisInMachineCoodinates(GrblComm::AXIS_Z, grbl_comm.GetAxisMachinePosition(GrblComm::AXIS_Z) + dw_clearance.GetNumber(), 0u, cmd_id);
            // Current state
            state = PROBE_ASCEND;
          }
        }
        else if(precise_btn.GetPressed() && (iteration == PROBE_ITERATION_FIRST))
        {
          // Move probe away work piece to give more space to rotate the probe
          result = grbl_comm.ProbeAxisTowardWorkpiece(axis, -(dw_tip_diameter.GetNumber() / 2 * dir), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_SEARCH_FEED)), cmd_id, false, false);
          // Turn probe automatically after move away is done
          if(ProbeScr::GetInstance().IsAutoTurn())
          {
            iteration = PROBE_ITERATION_TURN;
          }
          else
          {
            // Set Message Box parameters and callback
            msg_box.Setup("Action needed", "Turn probe 180 degrees\nand press continue");
            // Show message box with request
            msg_box.Show(10000u);
            // Set iteration to prevent entering this again
            iteration = PROBE_ITERATION_MSGBOX_SHOW;
          }
        }
        else if(iteration == PROBE_ITERATION_TURN)
        {
          // Moved away - turn probe
          result = ProbeScr::GetInstance().TurnProbe(+1, cmd_id);
          // Second iteration starts when turn is done
          state = PROBE_START;
          iteration = PROBE_ITERATION_SECOND;
        }
        else
        {
          ; // Do nothing - MISRA rule
        }
      }
      // ***************************************************************************
      // *** Return to save position ***********************************************
      // ***************************************************************************
      else if(state == PROBE_ASCEND)
      {
        // Use probe command to move axis over the edge. Strict flag set to false
        // because we don't expect probe to be triggered, we using it as safety
        // to prevent probe damage in case clearance not big enough.
        result = grbl_comm.ProbeAxisTowardWorkpiece(axis, measured_pos + (dw_tip_diameter.GetNumber() / 2 * dir) - grbl_comm.GetAxisMachinePosition(axis), grbl_comm.ConvertMetricFeedToUnitsX100(NVM::GetInstance().GetValue(NVM::PROBE_SEARCH_FEED)), cmd_id, false, false);
        // Probe max state - done sequence
        state = PROBE_RETURN;
      }
      // ***************************************************************************
      // *** End of sequence *******************************************************
      // ***************************************************************************
      else if(state == PROBE_RETURN)
      {
        // Turn probe back, otherwise repeated measurements wrap cable around spindle
        if((iteration == PROBE_ITERATION_SECOND) && ProbeScr::GetInstance().IsAutoTurn())
        {
          result = ProbeScr::GetInstance().TurnProbe(-1, cmd_id);
          // Sequence is reset after turn is done
          iteration = PROBE_ITERATION_TURN_BACK;
        }
        else
        {
          // Done probing
          ResetProbeSequence();
        }
      }
      else
      {
        ; // Do nothing - MISRA rule
      }
    }
  }
  // Error check - if command was sent, but not accepted by controller TODO: do we need this?
  else if(cmd_id && (grbl_comm.GetCmdResult(cmd_id) != GrblComm::Status_Cmd_Not_Executed_Yet) && (grbl_comm.GetCmdResult(cmd_id) != GrblComm::Status_OK))
  {
    // Set error to stop sequence
    result = Result::ERR_CANNOT_EXECUTE;
  }
  else
  {
    ; // Do nothing - MISRA rule
  }

  if(result.IsBad())
  {
    // Send Stop command
    grbl_comm.Stop();
    // Clear state
    ResetProbeSequence();
  }

  // Return ok - we don't check semaphore give error, because we don't need to.
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   ProcessCallback function   ********************************************
// *****************************************************************************
Result EdgeFinderTab::ProcessCallback(const void* ptr)
{
  // Change anything only if probing isn't started
  if(state == PROBE_CNT)
  {
    // We can start probing only in IDLE state and if probing isn't started yet
    // Check button
    if(ptr == &Application::GetInstance().GetLeftButton())
    {
      if(grbl_comm.GetState() == GrblComm::IDLE)
      {
        // Start probing sequence
        state = PROBE_START;
        // Set first iteration
        iteration = PROBE_ITERATION_FIRST;
        // Disable screen change
        ProbeScr::GetInstance().DisableScreenChange();
      }
    }
    // X data window
    else if(ptr == &dw_real[GrblComm::AXIS_X])
    {
      dw_real[GrblComm::AXIS_X].SetSelected(true);
      dw_real[GrblComm::AXIS_Y].SetSelected(false);
      dw_real[GrblComm::AXIS_Z].SetSelected(false);
      precise_btn.Enable();
      plus_btn.Enable();
    }
    // Y data window
    else if(ptr == &dw_real[GrblComm::AXIS_Y])
    {
      dw_real[GrblComm::AXIS_Y].SetSelected(true);
      dw_real[GrblComm::AXIS_X].SetSelected(false);
      dw_real[GrblComm::AXIS_Z].SetSelected(false);
      precise_btn.Enable();
      plus_btn.Enable();
    }
    // Z data window
    else if(ptr == &dw_real[GrblComm::AXIS_Z])
    {
      dw_real[GrblComm::AXIS_Z].SetSelected(true);
      dw_real[GrblComm::AXIS_X].SetSelected(false);
      dw_real[GrblComm::AXIS_Y].SetSelected(false);
      // Precise button can't be used with Z axis
      precise_btn.Disable();
      // Z probe can go only to negative direction
      plus_btn.Disable();
      ProcessCallback(&minus_btn);
    }
    // Minus button
    else if(ptr == &minus_btn)
    {
      minus_btn.SetPressed(true);
      plus_btn.SetPressed(false);
    }
    // Plus button
    else if(ptr == &plus_btn)
    {
      plus_btn.SetPressed(true);
      minus_btn.SetPressed(false);
    }
    // Clearance data window
    else if(ptr == &dw_clearance)
    {
      dw_clearance.SetSelected(true);
    }
    // Precise button
    else if(ptr == &precise_btn)
    {
      precise_btn.SetPressed(!precise_btn.GetPressed());
    }
    else
    {
      ; // Do nothing - MISRA rule
    }
  }
  else
  {
    if(ptr == &msg_box)
    {
      // If "Ok" button pressed and we in correct iteration state
      if((msg_box.GetResult() == Result::RESULT_OK) && (iteration == PROBE_ITERATION_MSGBOX_SHOW))
      {
        // Start probe sequence
        state = PROBE_START;
        iteration = PROBE_ITERATION_SECOND;
      }
      else // Cancel button pressed
      {
        // Stop probing
        ResetProbeSequence();
      }
    }
  }

  // Always good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Private: ResetProbeSequence function   ********************************
// *****************************************************************************
void EdgeFinderTab::ResetProbeSequence()
{
  // Clear state
  state = PROBE_CNT;
  // Clear iteration
  iteration = PROBE_ITERATION_CNT;
  // Clear CMD ID
  cmd_id = 0u;
  // Enable screen change
  ProbeScr::GetInstance().EnableScreenChange();
}

// *************************************************************************
// ***   Private: ProcessEncoderCallback function   ************************
// *************************************************************************
Result EdgeFinderTab::ProcessEncoderCallback(EdgeFinderTab* obj_ptr, void* ptr)
{
  Result result = Result::ERR_NULL_PTR;

  // Check pointer
  if(obj_ptr != nullptr)
  {
    // Cast pointer to "this". Since we can't use non-static members as callback,
    // we have to provide pinter to object.
    EdgeFinderTab& ths = *obj_ptr;
    // Cast pointer itself to integer value
    int32_t enc_val = (int32_t)ptr;

    // Process it. Change anything only if probing isn't started: the probing
    // sequence reads these windows at every step, so a change mid-sequence
    // would corrupt already calculated motion targets.
    if((enc_val != 0) && (ths.state == PROBE_CNT))
    {
      // Change clearance
      if(ths.dw_clearance.IsSelected())
      {
        ths.dw_clearance.SetNumber(ths.dw_clearance.GetNumber() + enc_val * (ths.grbl_comm.IsMetric() ? 100 : 10));
      }
    }
    // Set ok result
    result = Result::RESULT_OK;
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   EdgeFinderTab: Private constructor   **********************************
// *****************************************************************************
EdgeFinderTab::EdgeFinderTab() : msg_box(Application::GetInstance().GetMsgBox()) {};

// *****************************************************************************
// *****************************************************************************
// ***   TOOL OFFSET TAB   *****************************************************
// *****************************************************************************
// *****************************************************************************

// *****************************************************************************
// ***   Get Instance   ********************************************************
// *****************************************************************************
ToolOffsetTab& ToolOffsetTab::GetInstance()
{
  static ToolOffsetTab tool_offset_tab;
  return tool_offset_tab;
}

// *****************************************************************************
// ***   ToolOffsetTab Setup   *************************************************
// *****************************************************************************
Result ToolOffsetTab::Setup(int32_t y, int32_t height)
{
  int32_t start_y = y + BORDER_W;
  // Data window height
  uint32_t window_height = Font_8x12::GetInstance().GetCharH() * 5u;

  // Tool offset position
  dw_tool.SetParams(BORDER_W, start_y + BORDER_W, display_drv.GetScreenW() - BORDER_W*2,  window_height, 7u, grbl_comm.GetReportUnitsPrecision());
  dw_tool.SetBorder(BORDER_W, COLOR_BLUE);
  dw_tool.SetDataFont(Font_8x12::GetInstance(), 2u);
  dw_tool.SetNumber(grbl_comm.GetToolLengthOffset()); // Get current position at startup
  dw_tool.SetUnits(grbl_comm.GetReportUnits(), DataWindow::RIGHT);
  dw_tool.SetCallback(AppTask::GetCurrent());
  dw_tool.SetActive(false);
  // Tool caption: tool number with tool table, empty without it
  name_tool.SetParams("", dw_tool.GetStartX() + BORDER_W*2, dw_tool.GetStartY() + BORDER_W*2, COLOR_WHITE, Font_12x16::GetInstance());
  // Measure offset button
  get_offset_btn.SetParams("MEASURE OFFSET", BORDER_W, dw_tool.GetEndY() + BORDER_W*2, (display_drv.GetScreenW() - BORDER_W*3) / 2, Font_8x12::GetInstance().GetCharH() * 5, true);
  get_offset_btn.SetCallback(AppTask::GetCurrent());
  // Clear offset button
  clear_offset_btn.SetParams("CLEAR OFFSET", get_offset_btn.GetEndX() + BORDER_W, dw_tool.GetEndY() + BORDER_W*2, (display_drv.GetScreenW() - BORDER_W*3) / 2, Font_8x12::GetInstance().GetCharH() * 5, true);
  clear_offset_btn.SetCallback(AppTask::GetCurrent());

  // Tool diameter, under the offset buttons: it belongs to the tool. Shown
  // only with the tool table(UpdateMode()), the row is empty without it.
  dw_diameter.SetParams(BORDER_W, get_offset_btn.GetEndY() + BORDER_W*2, display_drv.GetScreenW() - BORDER_W*2,  window_height, 7u, grbl_comm.GetReportUnitsPrecision());
  dw_diameter.SetBorder(BORDER_W, COLOR_CYAN);
  dw_diameter.SetDataFont(Font_8x12::GetInstance(), 2u);
  dw_diameter.SetNumber(0);
  dw_diameter.SetUnits(grbl_comm.GetReportUnits(), DataWindow::RIGHT);
  dw_diameter.SetCallback(AppTask::GetCurrent());
  dw_diameter.SetActive(true);
  // Diameter caption, drawn over the window like the tool caption
  name_diameter.SetParams("DIAMETER", dw_diameter.GetStartX() + BORDER_W*2, dw_diameter.GetStartY() + BORDER_W*2, COLOR_WHITE, Font_8x12::GetInstance());

  // Base position: window in the left half, measure button in the right half
  int32_t half_w = (display_drv.GetScreenW() - BORDER_W*3) / 2;
  // Tool offset Name, over the base window
  name_base.SetParams("BASE POSITION", 0, 0, COLOR_WHITE, Font_12x16::GetInstance());
  name_base.Move(BORDER_W + (half_w / 2) - (name_base.GetWidth() / 2), dw_diameter.GetEndY() + BORDER_W * 2u);
  // Tool offset position
  dw_base.SetParams(BORDER_W, name_base.GetEndY() + BORDER_W, half_w,  window_height, 7u, grbl_comm.GetReportUnitsPrecision());
  dw_base.SetBorder(BORDER_W, COLOR_MAGENTA);
  dw_base.SetDataFont(Font_8x12::GetInstance(), 2u);
  dw_base.SetNumber(0); // Get current position at startup
  // Units under the number: the half width window has no room right of it
  dw_base.SetUnits(grbl_comm.GetReportUnits(), DataWindow::BOTTOM_RIGHT);
  dw_base.SetCallback(AppTask::GetCurrent());
  dw_base.SetActive(false);
  // Base window is reset above: Setup() runs at boot and on controller
  // settings change(metric/imperial flip), so the base must be measured again
  base_valid = false;
  // Measure offset button
  get_base_btn.SetParams("MEASURE BASE", dw_base.GetEndX() + 1 + BORDER_W, dw_base.GetStartY(), half_w, window_height, true);
  get_base_btn.SetCallback(AppTask::GetCurrent());

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Show   ****************************************************************
// *****************************************************************************
Result ToolOffsetTab::Show()
{
  // Tool offset window and name: name after the window to be drawn over it
  dw_tool.Show(100);
  name_tool.Show(100);
  // Base position window and name
  name_base.Show(100);
  dw_base.Show(100);

  // Fill all windows
  for(uint32_t i = 0u; i < grbl_comm.GetLimitedNumberOfAxis(3u); i++)
  {
    DataWindow& dw_real = Application::GetInstance().GetRealDataWindow(i);
    String& dw_real_name = Application::GetInstance().GetRealDataWindowNameString(i);

    // Real position
    dw_real.SetParams(BORDER_W + ((display_drv.GetScreenW() - BORDER_W * 4) / 3 + BORDER_W) * i, Application::GetInstance().GetScreenEndY() - Font_8x12::GetInstance().GetCharH() * 2u - BORDER_W, (display_drv.GetScreenW() - BORDER_W * 4) / 3, Font_8x12::GetInstance().GetCharH() * 2u, 7u, grbl_comm.GetReportUnitsPrecision());
    dw_real.SetBorder(BORDER_W / 2, COLOR_GREY);
    dw_real.SetDataFont(Font_8x12::GetInstance());
    dw_real.SetUnits(grbl_comm.GetReportUnits(), DataWindow::RIGHT, Font_6x8::GetInstance());
    // Axis Name
    dw_real_name.SetParams(grbl_comm.GetAxisName(i), 0, 0, COLOR_WHITE, Font_6x8::GetInstance());
    dw_real_name.Move(dw_real.GetStartX() + BORDER_W, dw_real.GetStartY() + BORDER_W);

    dw_real.Show(100);
    dw_real_name.Show(100);
  }

  // Measure offset button
  get_offset_btn.Show(102);
  // Clear offset button
  clear_offset_btn.Show(102);
  // Measure base button
  get_base_btn.Show(102);

  // Request offsets and tool table to show it
  grbl_comm.RequestOffsets();

  // Forced: Left Soft button is shared by all tabs and has to be set up again
  UpdateMode(true);

  // Set encoder callback handler
  InputDrv::GetInstance().AddEncoderCallbackHandler(AppTask::GetCurrent(), reinterpret_cast<CallbackPtr>(ProcessEncoderCallback), this, enc_cble);

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Hide   ****************************************************************
// *****************************************************************************
Result ToolOffsetTab::Hide()
{
  // Stop the probing sequence - see CenterFinderTab::Hide()
  StopProbing();

  // Delete encoder callback handler
  InputDrv::GetInstance().DeleteEncoderCallbackHandler(enc_cble);

  // In case if it shown, we should hide it. Otherwise a stale box callback
  // would be routed to the next screen and misinterpreted there.
  change_box.Hide();

  // Tool offset window and name
  name_tool.Hide();
  dw_tool.Hide();
  // Diameter window and name
  name_diameter.Hide();
  dw_diameter.Hide();

  // Base position window and name
  name_base.Hide();
  dw_base.Hide();

  // Axis data
  for(uint32_t i = 0u; i < GrblComm::AXIS_CNT; i++)
  {
    Application::GetInstance().GetRealDataWindow(i).Hide();
    Application::GetInstance().GetRealDataWindowNameString(i).Hide();
  }

  // Measure offset button
  get_offset_btn.Hide();
  // Clear offset button
  clear_offset_btn.Hide();
  // Measure base button
  get_base_btn.Hide();

  // Show Left Soft button because we hided it earlier
  Application::GetInstance().GetLeftButton().Show();

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   TimerExpired function   ***********************************************
// *****************************************************************************
Result ToolOffsetTab::TimerExpired(uint32_t interval)
{
  Result result = Result::RESULT_OK;

  // Switch between tool table and direct offset if it changed. Not while
  // measuring: the result is written as the measurement was started, to the
  // tool selected then. Table can arrive later, the first $# answer brings it.
  if(state == PROBE_CNT) UpdateMode(false);

  if(table_mode)
  {
    // Number of tools can decrease. Not while measuring - see above.
    if((state == PROBE_CNT) && (tool > grbl_comm.GetToolTableCount())) tool = grbl_comm.GetToolTableCount();
    // Offset and diameter of the selected tool from the tool table
    dw_tool.SetNumber(grbl_comm.GetToolOffset(tool));
    dw_diameter.SetNumber(GetToolDiameter(tool));
    // Tool number and if it is current
    UpdateToolName();
  }
  else
  {
    // Set actual tool offset
    dw_tool.SetNumber(grbl_comm.GetToolLengthOffset());
  }

  // Base position is measured in machine coordinates: controller reboot,
  // re-homing or alarm that can lose the position(sudden halt: hard limit,
  // reset while moving, e-stop) can shift the machine coordinate space, so
  // the stored base can't be trusted anymore and must be measured again.
  // Other alarms(probe fail, soft limit) keep the position. Alarm without
  // known code is taken as one that loses it.
  uint8_t alarm = grbl_comm.GetAlarm();
  bool position_lost = (alarm == GrblComm::Alarm_HardLimit) || (alarm == GrblComm::Alarm_AbortCycle) ||
                       (alarm == GrblComm::Alarm_EStop) || (alarm == GrblComm::Alarm_Unknown);
  if((grbl_comm.GetState() == GrblComm::UNKNOWN) || (grbl_comm.GetState() == GrblComm::HOME) || position_lost)
  {
    // Window shows zero as before the first measurement
    if(base_valid) dw_base.SetNumber(0);
    base_valid = false;
  }

  // Error check - if state isn't IDLE, RUN or HOLD we should abort probing
  // sequence: probe alarm(missed tool setter, e-stop, limit) produces
  // neither "ok" nor "error" response, so the sequence would wait for the
  // command result forever with the screen change disabled.
  if((grbl_comm.GetState() != GrblComm::IDLE) && (grbl_comm.GetState() != GrblComm::RUN) && (grbl_comm.GetState() != GrblComm::HOLD))
  {
    StopProbing();
  }

  // If we in probing cycle
  if(state != PROBE_CNT)
  {
    // No command sent yet - start probing
    if(cmd_id == 0u)
    {
      // Z goes back here after probing. Taken now, not on the button press:
      // ATC changes the tool before and moves Z, a longer tool touches higher
      // and going back to the Z before the change could push it down.
      z_position = grbl_comm.GetAxisMachinePosition(GrblComm::AXIS_Z);
      // Try to probe Z axis -1 meter at feed 100 mm/min
      result = grbl_comm.ProbeAxisTowardWorkpiece(GrblComm::AXIS_Z, grbl_comm.GetAxisPosition(GrblComm::AXIS_Z) - grbl_comm.ConvertMetricToUnits(1000000), grbl_comm.ConvertMetricFeedToUnitsX100(100u), cmd_id);
      // Check result
      if(result == Result::ERR_CANNOT_EXECUTE)
      {
        StopProbing();
        // Set ok result since we cancelled probing
        result = Result::RESULT_OK;
      }
    }
    // If we send command and this command executed successfully
    else if((grbl_comm.GetCmdResult(cmd_id) == GrblComm::Status_OK) && (grbl_comm.IsStatusReceivedAfterCmd(cmd_id)) && (grbl_comm.GetState() == GrblComm::IDLE))
    {
      // Tool is changed - probing starts next time
      if(tool_change)
      {
        tool_change = false;
        cmd_id = 0u;
      }
      // Check the report for our probe command was received and the probe
      // contacted the tool setter: a lost or garbled [PRB:...] report
      // otherwise leaves the PREVIOUS probe position in the getter and a
      // wrong offset would be measured and applied silently.
      else if(!grbl_comm.IsProbeDataReceived() || !grbl_comm.IsProbeSucceed())
      {
        result = Result::ERR_CANNOT_EXECUTE;
      }
      else
      {
        // ID for commands that aren't tracked
        uint32_t id = 0u;
        // Get probe Z position
        int32_t probe_pos = grbl_comm.GetProbeMachinePosition(GrblComm::AXIS_Z);
        // If we tried base - update base data window
        if(state == PROBE_BASE)
        {
          // Base is the position of a tool without length offset: the active
          // offset is subtracted, whatever set it(tool table, G43.1 or the
          // controller at startup). Nothing is sent: current tool and offset
          // stay as they are, so the work coordinates don't change.
          dw_base.SetNumber(probe_pos - grbl_comm.GetToolLengthOffset());
          // Base is measured and can be used for tool offset measurements
          base_valid = true;
        }
        else if(state == PROBE_TOOL) // If tried tool
        {
          // Calculate difference between base and tool
          int32_t tool_diff = probe_pos - dw_base.GetNumber();
          // Write it to the tool table and apply offset of the measured tool
          if(table_mode)
          {
            if(grbl_comm.SetToolTableOffset(tool, tool_diff, id).IsGood())
            {
              if(ApplyTool(tool, id).IsBad()) ShowToolChangeError();
            }
            else
            {
              ShowError("Can't write offset\nto the tool table:\nmachine isn't idle.");
            }
          }
          // Or set tool offset directly
          else if(grbl_comm.SetToolLengthOffset(tool_diff).IsBad())
          {
            ShowError("Can't set offset:\nmachine isn't idle.");
          }
          else
          {
            ; // Do nothing - MISRA rule
          }
        }
        else
        {
          ; // Do nothing
        }
        // Whatever was written: nothing moves, so no Stop. Z goes back up
        // from the tool setter anyway.
        // Request offsets to update it on the display
        grbl_comm.RequestOffsets();
        // Move Z axis to the point before probing at feed 500 mm/min
        grbl_comm.JogInMachineCoodinates(GrblComm::AXIS_Z, z_position, grbl_comm.ConvertMetricFeedToUnitsX100(500u));
        // Done
        StopProbing();
      }
    }
    // Error check - if command was sent, but not accepted by controller TODO: do we need this?
    else if(cmd_id && (grbl_comm.GetCmdResult(cmd_id) != GrblComm::Status_Cmd_Not_Executed_Yet) && (grbl_comm.GetCmdResult(cmd_id) != GrblComm::Status_OK))
    {
      // Set error to stop sequence
      result = Result::ERR_CANNOT_EXECUTE;
    }
    else
    {
      ; // Do nothing
    }
  }

  if(result.IsBad())
  {
    // Send Stop command
    grbl_comm.Stop();
    // Stop probing
    StopProbing();
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   ProcessCallback function   ********************************************
// *****************************************************************************
Result ToolOffsetTab::ProcessCallback(const void* ptr)
{
  Result result = Result::RESULT_OK;
  // ID for commands that aren't tracked
  uint32_t id = 0u;

  // Tool offset or diameter entered
  if(ptr == &change_box)
  {
    if(change_box.GetResult() && table_mode && (state == PROBE_CNT))
    {
      // Diameter: written alone, nothing to apply - G43 doesn't use it,
      // cutter compensation takes it from the table when it is programmed
      if(change_box.GetId() == CHANGE_DIAMETER)
      {
        // Radius is half of the diameter. Odd diameter gives one more decimal
        // (diameter * 5 with ten times the scaler), so it is sent exactly.
        int32_t d = change_box.GetValue();
        int32_t scaler = grbl_comm.GetReportUnitsScaler();
        Decimal32 r = (d % 2) ? Decimal32(d * 5, scaler * 10u) : Decimal32(d / 2, scaler);
        result = grbl_comm.SetToolTableRadius(tool, r, id);
      }
      // Offset: write it
      else
      {
        result = grbl_comm.SetToolTableOffset(tool, change_box.GetValue(), id);
      }
      // Value isn't written if the machine isn't idle - tell why
      if(result.IsBad())
      {
        ShowError("Can't write\nthe tool table:\nmachine isn't idle.");
      }
      else
      {
        // Offset is applied if the tool is current
        if((change_box.GetId() != CHANGE_DIAMETER) && (tool == grbl_comm.GetCurrentTool()))
        {
          if(ApplyTool(tool, id).IsBad()) ShowToolChangeError();
        }
        // Read the table back
        grbl_comm.RequestOffsets();
      }
    }
  }
  // We can start probing only in IDLE state and if probing isn't started yet
  else if((grbl_comm.GetState() == GrblComm::IDLE) && (state == PROBE_CNT))
  {
    // Refuse to measure the tool offset without a valid base position: the
    // base window is 0 after boot and after a controller settings change,
    // and it is stale after a controller reboot or re-homing. The offset is
    // the difference to the base, so a wrong base silently applies an offset
    // of the full machine Z coordinate of the tool setter.
    if((ptr == &get_offset_btn) && (base_valid == false))
    {
      // Base can be measured with any tool: its active offset is subtracted
      ShowError("Measure BASE position\nfirst");
    }
    // Tool offset window: enter offset of the selected tool
    else if((ptr == &dw_tool) && table_mode)
    {
      // Tool caption is the title
      change_box.Setup(name_tool_str, grbl_comm.GetReportUnits(), grbl_comm.GetToolOffset(tool), -grbl_comm.ConvertMetricToUnits(1000000), grbl_comm.ConvertMetricToUnits(1000000), grbl_comm.GetReportUnitsPrecision());
      // Set AppTask
      change_box.SetCallback(AppTask::GetCurrent());
      // What is entered
      change_box.SetId(CHANGE_OFFSET);
      // Show change box
      change_box.Show(10000u);
    }
    // Tool diameter window: enter diameter of the selected tool
    else if((ptr == &dw_diameter) && table_mode)
    {
      // Title: tool and what is entered
      snprintf(diameter_title_str, NumberOf(diameter_title_str), "T%lu diameter", tool);
      // Zero to 500 mm - no cutter is bigger. Small title: it is long.
      change_box.Setup(diameter_title_str, grbl_comm.GetReportUnits(), GetToolDiameter(tool), 0, grbl_comm.ConvertMetricToUnits(500000), grbl_comm.GetReportUnitsPrecision(), 1u);
      // Set AppTask
      change_box.SetCallback(AppTask::GetCurrent());
      // What is entered
      change_box.SetId(CHANGE_DIAMETER);
      // Show change box
      change_box.Show(10000u);
    }
    // Left Soft button: make the selected tool current and apply its offset
    else if((ptr == &Application::GetInstance().GetLeftButton()) && table_mode)
    {
      if(grbl_comm.IsToolUsable(tool))
      {
        result = ApplyTool(tool, id);
        if(result.IsGood()) grbl_comm.RequestOffsets();
        else                ShowToolChangeError();
      }
      // With ATC such tool can't be measured either: it isn't loaded
      else if(grbl_comm.IsAtcPresent())
      {
        ShowError("Can't change tool:\nit has an offset on\nan axis other than Z.\nEnter its offset\nto clear it.");
      }
      else
      {
        ShowError("Can't select tool:\nit has an offset on\nan axis other than Z.\nMeasure or enter its\noffset to clear it.");
      }
    }
    // Deselect/unload tool button: no tool is current, offset is disabled
    else if((ptr == &clear_offset_btn) && table_mode)
    {
      result = grbl_comm.DeselectTool(id);
      if(result.IsGood()) grbl_comm.RequestOffsets();
      else                ShowToolChangeError();
    }
    // Check buttons
    else if((ptr == &get_base_btn) || (ptr == &get_offset_btn) || (ptr == &clear_offset_btn))
    {
      // Without tool table: clear button cancels tool length offset
      if(ptr == &clear_offset_btn)
      {
        // Clear tool length offset
        result |= grbl_comm.ClearToolLengthOffset();
        // Request offsets to show it
        result |= grbl_comm.RequestOffsets();
      }
      // Measurement doesn't clear the offset: probe position is in machine
      // coordinates. ATC loads the tool to measure first, without ATC it has
      // to be in the spindle. Base is measured with whatever tool is in the
      // spindle: no tool change, tool and offset stay as they are.
      else
      {
        if(ptr == &get_base_btn)
        {
          // Base is calculated with the active tool length offset: read it
          // again. Its answer arrives before the probe command is sent.
          result = grbl_comm.RequestOffsets();
        }
        else if(table_mode && grbl_comm.IsAtcPresent() && (tool != grbl_comm.GetCurrentTool()))
        {
          // Tool with an offset on an axis other than Z isn't loaded: that
          // offset isn't shown anywhere. Entering the offset clears it.
          if(grbl_comm.IsToolUsable(tool))
          {
            // Sequence waits for this command, so nothing is sent after it
            result = grbl_comm.ChangeTool(tool, cmd_id);
            tool_change = result.IsGood();
            // ATC can be offline
            if(result.IsBad()) ShowToolChangeError();
          }
          else
          {
            ShowError("Can't load tool:\nit has an offset on\nan axis other than Z.\nEnter its offset\nto clear it.");
            // No measurement
            result = Result::ERR_CANNOT_EXECUTE;
          }
        }
        else
        {
          ; // Do nothing - MISRA rule
        }
      }
      // Set state for probing only if result is good for previous commands
      if(result.IsGood() && ((ptr == &get_base_btn) || (ptr == &get_offset_btn)))
      {
        // Set current state
        if(ptr == &get_base_btn) state = PROBE_BASE;
        else                     state = PROBE_TOOL;
        // Disable screen change
        ProbeScr::GetInstance().DisableScreenChange();
      }
    }
  }

  // Always good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Private: UpdateMode function   ****************************************
// *****************************************************************************
void ToolOffsetTab::UpdateMode(bool force)
{
  // Tool table is used if controller reported it
  bool table = (grbl_comm.GetToolTableCount() > 0u);

  // Update the screen only if it changed or update is forced
  if(force || (table != table_mode))
  {
    table_mode = table;
    // Tool offset window is clickable with tool table: offset can be entered
    dw_tool.SetActive(table_mode);
    // Diameter window only with the tool table. Checked against the offset
    // window, so it is never shown while the tab is hidden.
    if(table_mode && dw_tool.IsShow())
    {
      dw_diameter.Show(100);
      name_diameter.Show(100);
    }
    else
    {
      name_diameter.Hide();
      dw_diameter.Hide();
    }
    if(table_mode)
    {
      // Select the current tool if it is in the table
      tool = grbl_comm.IsToolInTable(grbl_comm.GetCurrentTool()) ? grbl_comm.GetCurrentTool() : 1u;
      UpdateToolName();
      // Left Soft button makes the selected tool current(ATC changes it)
      Application::GetInstance().GetLeftButton().SetString(grbl_comm.IsAtcPresent() ? "CHANGE TOOL" : "SELECT TOOL");
      Application::GetInstance().GetLeftButton().Show(102);
      // Offset is cleared by entering zero, the button deselects the tool(ATC unloads it)
      clear_offset_btn.SetString(grbl_comm.IsAtcPresent() ? "UNLOAD TOOL" : "DESELECT TOOL");
    }
    else
    {
      ClearToolName();
      Application::GetInstance().GetLeftButton().Hide();
      clear_offset_btn.SetString("CLEAR OFFSET");
    }
  }
}

// *****************************************************************************
// ***   Private: GetToolDiameter function   ***********************************
// *****************************************************************************
int32_t ToolOffsetTab::GetToolDiameter(uint32_t t)
{
  // Twice the radius with one more decimal than the report units: a radius
  // entered as diameter / 2 gives back the diameter entered. Reported radius
  // is rounded by the controller, so an odd last digit may come back higher.
  int32_t d10 = grbl_comm.GetToolRadius(t).ToFixedPoint(grbl_comm.GetReportUnitsScaler() * 10u) * 2;
  // Round half away from zero to report units
  return (d10 + ((d10 < 0) ? -5 : 5)) / 10;
}

// *****************************************************************************
// ***   Private: UpdateToolName function   ************************************
// *****************************************************************************
void ToolOffsetTab::UpdateToolName()
{
  // Caption is set only when the tool changes: setting it redraws it
  if(tool != shown_tool)
  {
    name_tool.SetString(name_tool_str, NumberOf(name_tool_str), "T%lu", tool);
    shown_tool = tool;
  }
  // Green border if the selected tool is the current one, red if it can't be
  // selected: it has an offset on an axis other than Z
  if(tool == grbl_comm.GetCurrentTool())  dw_tool.SetBorderColor(COLOR_GREEN);
  else if(!grbl_comm.IsToolUsable(tool))  dw_tool.SetBorderColor(COLOR_RED);
  else                                    dw_tool.SetBorderColor(COLOR_BLUE);
}

// *****************************************************************************
// ***   Private: ApplyTool function   *****************************************
// *****************************************************************************
Result ToolOffsetTab::ApplyTool(uint32_t t, uint32_t& id)
{
  Result result = Result::RESULT_OK;

  // Tool that isn't usable stays as it is. Zero offset is a valid offset:
  // G43 with it is the same as G49, and the tool is shown as current.
  if(grbl_comm.IsToolUsable(t))
  {
    result = grbl_comm.ChangeTool(t, id);
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: ShowError function   *****************************************
// *****************************************************************************
void ToolOffsetTab::ShowError(const char* text)
{
  // Set Message Box parameters
  msg_box.Setup("Error", text);
  // Show message box
  msg_box.Show(10000u);
}

// *****************************************************************************
// ***   Private: ShowToolChangeError function   *******************************
// *****************************************************************************
void ToolOffsetTab::ShowToolChangeError()
{
  // ChangeTool() refuses offline ATC, otherwise the machine isn't idle
  if(grbl_comm.IsAtcPresent() && !grbl_comm.IsAtcOnline()) ShowError("Can't change tool:\nATC is offline.");
  else                                                      ShowError("Can't change tool:\nmachine isn't idle.");
}

// *****************************************************************************
// ***   Private: ClearToolName function   *************************************
// *****************************************************************************
void ToolOffsetTab::ClearToolName()
{
  name_tool.SetString("");
  shown_tool = 0u;
  dw_tool.SetBorderColor(COLOR_BLUE);
}

// *****************************************************************************
// ***   Private: StopProbing function   ***************************************
// *****************************************************************************
void ToolOffsetTab::StopProbing()
{
  // Clear cmd
  cmd_id = 0u;
  // Clear state
  state = PROBE_CNT;
  tool_change = false;
  // Enable screen change
  ProbeScr::GetInstance().EnableScreenChange();
}

// *****************************************************************************
// ***   Private: ProcessEncoderCallback function   ****************************
// *****************************************************************************
Result ToolOffsetTab::ProcessEncoderCallback(ToolOffsetTab* obj_ptr, void* ptr)
{
  Result result = Result::ERR_NULL_PTR;

  // Check pointer
  if(obj_ptr != nullptr)
  {
    // Cast pointer to "this". Since we can't use non-static members as callback,
    // we have to provide pinter to object.
    ToolOffsetTab& ths = *obj_ptr;
    // Cast pointer itself to integer value
    int32_t enc_val = (int32_t)ptr;

    // Select tool, not while probing: the selected tool is the one being measured
    if((enc_val != 0) && ths.table_mode && (ths.state == PROBE_CNT))
    {
      int32_t new_tool = (int32_t)ths.tool + enc_val;
      if(new_tool < 1) new_tool = 1;
      if(new_tool > (int32_t)ths.grbl_comm.GetToolTableCount()) new_tool = (int32_t)ths.grbl_comm.GetToolTableCount();
      ths.tool = (uint32_t)new_tool;
    }
    // Set ok result
    result = Result::RESULT_OK;
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   ToolOffsetTab constructor   *******************************************
// *****************************************************************************
ToolOffsetTab::ToolOffsetTab() : msg_box(Application::GetInstance().GetMsgBox()), change_box(Application::GetInstance().GetChangeValueBox()) {};
