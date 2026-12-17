//******************************************************************************
//  @file GCodeGeneratorScr.cpp
//  @author Nicolai Shlapunov
//
//  @details CodeGeneratorScr: User CodeGeneratorScr Class, implementation
//
//  @copyright Copyright (c) 2025, Devtronic & Nicolai Shlapunov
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
#include "GCodeGeneratorScr.h"
#include "Application.h"

#include "fatfs.h"
#include <cctype> // For tolower()
#include <cstdio> // For vsnprintf()

// *****************************************************************************
// ***   Get Instance   ********************************************************
// *****************************************************************************
GCodeGeneratorScr& GCodeGeneratorScr::GetInstance()
{
  static GCodeGeneratorScr gcodegeneratorscr;
  return gcodegeneratorscr;
}

// *****************************************************************************
// ***   CodeGeneratorScr Setup   **********************************************
// *****************************************************************************
Result GCodeGeneratorScr::Setup(int32_t y, int32_t height)
{
  // Tabs for screens
  tabs.SetParams(0, y, DisplayDrv::GetInstance().GetScreenW(), 40, 2u);
  // Current loaded script tab
  tabs.SetText(0u, "----", nullptr, Font_10x18::GetInstance());
  // Scripts tab
  tabs.SetText(1u, "Scripts", nullptr, Font_10x18::GetInstance());
  // Set callback
  tabs.SetCallback(AppTask::GetCurrent());

  // Fill menu_items
  for(uint32_t i = 0u; i < NumberOf(menu_items); i++)
  {
    menu_items[i].text = str[i];
    menu_items[i].n = sizeof(str[i]);
  }
  // Set callback
  menu.SetCallback(AppTask::GetCurrent(), this, reinterpret_cast<CallbackPtr>(ProcessMenuOkCallback), reinterpret_cast<CallbackPtr>(ProcessMenuCancelCallback));
  // Setup menu
  menu.Setup(menu_items, NumberOf(menu_items), 0, y + tabs.GetHeight(), display_drv.GetScreenW(), height - Font_8x12::GetInstance().GetCharH() * 2u - BORDER_W * 2 - tabs.GetHeight());
  // Set number of items in menu
  menu.SetCount(0);

  // Set interpreter output callback
  interpreter.SetOutput(OutputCallback, this);
  // Set functions scripts can call
  interpreter.SetHostFunctions(HOST_FUNCTIONS, HOST_FUNCTIONS_CNT, this);
  // Script runs in slices of milliseconds
  interpreter.SetClock(RtosTick::GetTimeMs);

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Show   ****************************************************************
// *****************************************************************************
Result GCodeGeneratorScr::Show()
{
  // Show free memory info
  Application::GetInstance().ShowMemoryInfo();

  // Show tabs
  tabs.Show(2000);

  // If we don't have loaded script - open "Scripts" tab
  if(p_text == nullptr) tabs.SetSelectedTab(1u);
  // Call Process callback to redraw files or parameters
  ProcessCallback(&tabs);

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   Hide   ****************************************************************
// *****************************************************************************
Result GCodeGeneratorScr::Hide()
{
  // Screen goes away in the middle of generation: stop it like Abort
  if(generating)
  {
    EndGeneration();
    ReleaseOutputPointer();
  }

  // Hide free memory info
  Application::GetInstance().HideMemoryInfo();

  // Hide change box if it on the screen now
  change_box.Hide();
  // Hide menu
  menu.Hide();
  // Show tabs
  tabs.Hide();

  // All good
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   TimerExpired function   ***********************************************
// *****************************************************************************
Result GCodeGeneratorScr::TimerExpired(uint32_t interval)
{
  // Script is running - next slice
  if(generating)
  {
    bool success = interpreter.Continue(SCRIPT_SLICE_MS);
    // Script ended(or failed)
    if(!interpreter.IsRunning())
    {
      // Hide message box with Abort, FinishGeneration() may show another one
      EndGeneration();
      FinishGeneration(success);
    }
  }

  // Return ok - we don't check semaphore give error, because we don't need to.
  return Result::RESULT_OK;
}

// *****************************************************************************
// ***   IsScriptFile function(file scope)   ***********************************
// *****************************************************************************
// * Returns true if directory entry is a script file for the current mode of
// * operation(.ms* for mill, .ls* for lathe, not a directory). Used by the
// * menu fill and the open handler: both must use the same filter, since the
// * file is found by its index.
static bool IsScriptFile(const FILINFO& fno)
{
  // Check extension - we want .ms or .ls
  bool add_file = false;
  // Index variable
  uint32_t i = 0u;
  // Find end of the filename
  for(; i < NumberOf(fno.fname); i++) if(fno.fname[i] == '\0') break;
  // Check extension(only if the name is long enough, otherwise i -= 3u underflows)
  for(i -= ((i >= 3u) ? 3u : 0u); i > 0; i--)
  {
    // Check if extension is .ms* or .ls*
    if((fno.fname[i] == '.') && (tolower(fno.fname[i+2]) == 's'))
    {
      // Allow only .ms* files for mill and .ls* files for lathe
      if(((GrblComm::GetInstance().GetModeOfOperation() == GrblComm::MODE_OF_OPERATION_MILL)  && (tolower(fno.fname[i+1]) == 'm')) ||
         ((GrblComm::GetInstance().GetModeOfOperation() == GrblComm::MODE_OF_OPERATION_LATHE) && (tolower(fno.fname[i+1]) == 'l')) ||
         ((GrblComm::GetInstance().GetModeOfOperation() == GrblComm::MODE_OF_OPERATION_CNT)) ) // If not connected to the controller - show all scripts
      {
        add_file = true;
        break;
      }
    }
  }
  // It should be a file with the proper extension, not a directory
  return (add_file && !(fno.fattrib & AM_DIR));
}

// *****************************************************************************
// ***   Private: ProcessMenuOkCallback function   *****************************
// *****************************************************************************
Result GCodeGeneratorScr::ProcessMenuOkCallback(GCodeGeneratorScr* obj_ptr, void* ptr)
{
  Result result = Result::ERR_NULL_PTR;

  // Check pointer
  if(obj_ptr != nullptr)
  {
    // Cast pointer to "this". Since we can't use non-static members as callback,
    // we have to provide pinter to object.
    GCodeGeneratorScr& ths = *obj_ptr;
    // Convert pointer to index
    uint32_t idx = (uint32_t)ptr;

    // If tab 0 is selected - we in code generator mode
    if(ths.tabs.GetSelectedTab() == 0u)
    {
      if(ths.p_text != nullptr)
      {
        // Last string - Generate
        if(idx == (uint32_t)ths.interpreter.GetGlobalVariablesCnt())
        {
          // We can generate program only in IDLE or UNKNOWN state
          if((ths.grbl_comm.GetState() == GrblComm::IDLE) || (ths.grbl_comm.GetState() == GrblComm::UNKNOWN))
          {
            // Variable to store allocated size
            uint32_t size = 0u;
            // Allocate buffer for the result
            char *txt = ths.AllocateOutputBuffer(size);

            // Set output buffer and if successful
            if(txt != nullptr)
            {
              // Generate GCode for ProgramSender: the first slice right away
              bool success = ths.interpreter.Execute(SCRIPT_SLICE_MS);
              // Script still runs - the rest from TimerExpired(), with a
              // message box to abort it
              if(ths.interpreter.IsRunning())
              {
                ths.generating = true;
                ths.msg_box.Setup("Generating", "Script is running...");
                ths.msg_box.SetLeftButton("");
                ths.msg_box.SetRightButton("Abort");
                ths.msg_box.SetCallback(AppTask::GetCurrent(), reinterpret_cast<CallbackPtr>(ProcessAbortCallback), &ths);
                ths.msg_box.Show(10000u);
              }
              else
              {
                ths.FinishGeneration(success);
              }
            }
            else
            {
              // If output buffer can't be set(allocation failed) - display message box with an error
              ths.msg_box.Setup("Error", "Can't allocate buffer\nfor the result.\n");
              // Show message box with request
              ths.msg_box.Show(10000u);
            }
          }
          else
          {
            // If unsuccessful - display message box with an error
            ths.msg_box.Setup("Error", "Script can be run in IDLE or UNKNOWN state");
            // Show message box with request
            ths.msg_box.Show(10000u);
          }
        }
        else
        {
          int var_val = 0;
          int32_t scaler = 1u;
          uint32_t precision = 0;
          // Get variable name and value
          ths.interpreter.GetGlobalVariableValue(idx, var_val);
          ths.GetGlobalVariableDescription(idx, ths.change_box_caption_str, NumberOf(ths.change_box_caption_str));
          ths.GetGlobalVariableScaler(idx, scaler);
          // Check if it enum
          if(scaler == 0)
          {
            // Add 1 to variable after one click
            var_val += 1;
            // Check overflow
            if(var_val >= ths.GetGlobalVariableEnumCount(idx)) var_val = 0;
            // Set variable value
            ths.interpreter.SetGlobalVariableValue(idx, var_val);
            // Update strings on display
            ths.UpdateMenuStrings();
          }
          else
          {
            int32_t min_val = 0;
            int32_t max_val = 0;
            ths.GetGlobalVariableMinVal(idx, min_val);
            ths.GetGlobalVariableMaxVal(idx, max_val);
            ths.GetGlobalVariableUnits(idx, ths.change_box_units_str, NumberOf(ths.change_box_units_str));
            // Convert scaler to precision
            while(scaler >= 10)
            {
              scaler /= 10;
              precision++;
            }
            // Setup object to change numerical parameters, title scale set to 1
            ths.change_box.Setup(ths.change_box_caption_str, ths.change_box_units_str, var_val, min_val, max_val, precision, 1u);
            // Set AppTask
            ths.change_box.SetCallback(AppTask::GetCurrent());
            // Save axis index as ID
            ths.change_box.SetId(idx);
            // Show change box
            ths.change_box.Show(10000u);
            // Update string on display
            ths.UpdateMenuStrings();
          }
        }
      }
    }
    else // otherwise we in a file open mode
    {
      // Find the script by rescanning the directory instead of parsing the
      // name back out of the padded menu text: the menu shows only 19
      // characters of the name, so a longer name either fails to open or -
      // worse - another script matching the truncated prefix could be opened.
      FILINFO fno;
      DIR dir;
      // Found flag
      bool found = false;

      // Open the scripts directory
      if(f_opendir(&dir, "Scripts") == FR_OK)
      {
        // Index of the current script file
        uint32_t file_idx = 0u;
        for(;;)
        {
          // Read a directory item, stop on error or end of dir
          if((f_readdir(&dir, &fno) != FR_OK) || (fno.fname[0] == 0)) break;
          // Count only script files - the same filter the menu fill uses,
          // so indexes match the menu positions
          if(IsScriptFile(fno))
          {
            // Check if it is the selected one
            if(file_idx == idx)
            {
              found = true;
              break;
            }
            file_idx++;
          }
        }
        f_closedir(&dir);
      }

      // Verify the found file against the displayed menu string: directory
      // content could change since the list was shown(card swap) and the
      // "-- Too many files! --" marker doesn't correspond to a file at all.
      if(found && (idx < NumberOf(ths.menu_items)))
      {
        // Buffer for the check string - same size as the menu item text
        char check_str[32u + 1u];
        snprintf(check_str, NumberOf(check_str), "%-19.19s%12lub", fno.fname, fno.fsize);
        // Clear flag if it doesn't match the menu item
        if(strcmp(check_str, ths.menu_items[idx].text) != 0) found = false;
      }
      else
      {
        found = false;
      }

      // Buffer for the file name with the directory prefix
      char fn[8u + NumberOf(fno.fname)] = {0};
      // Create full file name
      if(found) snprintf(fn, NumberOf(fn), "Scripts/%s", fno.fname);

      // Open file
      FRESULT fres = found ? f_open(&SDFile, fn, FA_OPEN_EXISTING | FA_READ) : FR_NO_FILE;
      // Write data to file
      if(fres == FR_OK)
      {
        // Get file size
        uint32_t fsize = f_size(&SDFile) + 1u;
        // Allocate memory for data and check if allocation was successful
        if(ths.AllocateProgramBuffer(fsize) != nullptr)
        {
          // Read bytes
          UINT wbytes = 0u;
          // Read text
          fres = f_read(&SDFile, ths.p_text, fsize, &wbytes);
          // And null-terminator to it
          ths.p_text[wbytes] = 0x00;
          // Read result: on SD error f_read() can return partial data and
          // a partially read script must not be interpreted
          bool loaded = ((fres == FR_OK) && (wbytes == fsize - 1u));

          // Set program buffer
          ths.interpreter.SetPgmBuffer(ths.p_text, fsize);

          // If file was read completely
          if(loaded)
          {
            // Check the program and find how much memory it needs
            int size = ths.interpreter.CalculateRequiredSize();
            // Check if result is good
            bool compiled = (size != 0);
            // Allocate memory for the compiled program
            if(compiled) compiled = (ths.AllocateCodeBuffer((uint32_t)size) != nullptr);
            // Compile it, global variables get their default values
            if(compiled) compiled = ths.interpreter.Compile(ths.p_code, size);
            // If compiled successfully
            if(compiled)
            {
              uint32_t i = 0u;
              // Copy string from the real file name(menu text is padded and
              // truncated). Last array element reserved for null-terminator
              // written after the cycle, so i can't exceed NumberOf() - 1u.
              for(i = 0u; i < NumberOf(script_caption_str) - 1u; i++)
              {
                // Copy character
                ths.script_caption_str[i] = fno.fname[i];
                // If end of string reached or '.' character found
                if((fno.fname[i] == '\0') || (fno.fname[i] == '.'))
                {
                  break; // break the cycle
                }
              }
              // Null-terminate it
              ths.script_caption_str[i] = '\0';
              // Set loaded script tab caption
              ths.tabs.SetText(0u, ths.script_caption_str, nullptr, Font_10x18::GetInstance());
              // Populate menu with global variables
              ths.UpdateMenuStrings();
              ths.menu.Show(100);
              ths.tabs.SetSelectedTab(0u);
            }
            else
            {
              // No error from the interpreter: allocation failed
              if(ths.interpreter.GetErrorText() == nullptr)
              {
                snprintf(ths.change_box_caption_str, NumberOf(change_box_caption_str), "Can't allocate buffer\nfor the script.");
              }
              else
              {
                ths.FormatError(ths.change_box_caption_str, NumberOf(change_box_caption_str));
              }
              // Display message box with an error
              ths.msg_box.Setup("Error", ths.change_box_caption_str);
              // Show message box with request
              ths.msg_box.Show(10000u);
              // Compile failed - release all allocated memory
              ths.ReleaseProgramPointer();
            }
          }
          else
          {
            // If read failed - release all allocated memory
            ths.ReleaseProgramPointer();
            // Display message box with an error
            ths.msg_box.Setup("Error", "Can't read the file!\n");
            // Show message box with request
            ths.msg_box.Show(10000u);
          }
        }
        else
        {
          // Display message box with an error
          ths.msg_box.Setup("Error", "Can't allocate buffer\nto read the file.\n");
          // Show message box with request
          ths.msg_box.Show(10000u);
        }
      }
      else
      {
        // If file can't be opened - display message box with an error
        ths.msg_box.Setup("Error", "Can't open the file!\n");
        // Show message box
        ths.msg_box.Show(10000u);
      }
      // Close file
      fres = f_close(&SDFile);
    }

    // Set ok result
    result = Result::RESULT_OK;
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: ProcessAbortCallback function   ******************************
// *****************************************************************************
Result GCodeGeneratorScr::ProcessAbortCallback(GCodeGeneratorScr* obj_ptr, void* ptr)
{
  Result result = Result::ERR_NULL_PTR;

  // Check pointer
  if(obj_ptr != nullptr)
  {
    // Cast pointer to "this"
    GCodeGeneratorScr& ths = *obj_ptr;
    // Only while the script runs: a press that came after it ended(or after
    // the screen was left) has nothing to abort
    if(ths.generating)
    {
      // No more slices, the paused run is abandoned(the next Execute() or
      // loading a script ends it)
      ths.EndGeneration();
      // Program is incomplete
      ths.ReleaseOutputPointer();
    }
    // All good
    result = Result::RESULT_OK;
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: EndGeneration function   *************************************
// *****************************************************************************
void GCodeGeneratorScr::EndGeneration()
{
  generating = false;
  // The box may be hidden already(Abort hides it itself)
  msg_box.Hide();
  // Message boxes report to Application again, as set in its Setup()
  msg_box.SetCallback(&Application::GetInstance());
}

// *****************************************************************************
// ***   Private: FinishGeneration function   **********************************
// *****************************************************************************
void GCodeGeneratorScr::FinishGeneration(bool success)
{
  // Output buffer, its size for the error text
  char* txt = out_buf;
  uint32_t size = out_size;
  // Program generated
  if(success)
  {
    // Save result if it is enabled in settings
    if(NVM::GetInstance().GetValue(NVM::SAVE_SCRIPT_RESULT))
    {
      // File write count
      UINT wbytes;
      // Mount SD
      FRESULT fres = f_mount(&SDFatFS, (TCHAR const*)SDPath, 0);
      // Open file
      if(fres == FR_OK) fres = f_open(&SDFile, "Result.nc", FA_CREATE_ALWAYS | FA_WRITE);
      // If file was opened - write data and close it regardless of the write result
      if(fres == FR_OK)
      {
        // Write data to file
        fres = f_write(&SDFile, ProgramSender::GetInstance().GetDataBufferPtr(), ProgramSender::GetInstance().GetDataBufferLength(), &wbytes);
        // Close file even if the write failed to avoid leaking the file handle
        f_close(&SDFile);
      }
    }
  }
  else
  {
    // If unsuccessful - put error text into the output buffer(the program in
    // it is incomplete)
    FormatError(txt, size);
    // And display message box with it
    msg_box.Setup("Error", txt);
    // Show message box with request
    msg_box.Show(10000u);
    // The buffer stays owned by this screen and is released when the message
    // box is dismissed.
  }
  // Interpreter is done with the output buffer which belongs to program
  // sender from now on: clear the pointer so a later variable reset(Cancel)
  // can't write into it
  out_buf = nullptr;
  // Switch to the Program Sender screen if successful. Last: it hides this
  // screen.
  if(success) Application::GetInstance().ChangeScreen(ProgramSender::GetInstance());
}

// *****************************************************************************
// ***   Private: ProcessMenuCancelCallback function   *************************
// *****************************************************************************
Result GCodeGeneratorScr::ProcessMenuCancelCallback(GCodeGeneratorScr* obj_ptr, void* ptr)
{
  Result result = Result::ERR_NULL_PTR;

  // Check pointer
  if(obj_ptr != nullptr)
  {
    // Cast pointer to "this". Since we can't use non-static members as callback,
    // we have to provide pinter to object.
    GCodeGeneratorScr& ths = *obj_ptr;
    // Convert pointer to index
    uint32_t idx = (uint32_t)ptr;

    // If tab 0 is selected - we in code generator mode
    if(ths.tabs.GetSelectedTab() == 0u)
    {
      // Last string - Generate
      if(idx < (uint32_t)ths.interpreter.GetGlobalVariablesCnt())
      {
        ths.interpreter.ResetGlobalVariableValue(idx);
        ths.UpdateMenuStrings();
      }
    }
    else
    {
      // If cancel pressed - release allocated memory
      ths.ReleaseProgramPointer();
    }

    // Set ok result
    result = Result::RESULT_OK;
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   ProcessCallback function   ********************************************
// *****************************************************************************
Result GCodeGeneratorScr::ProcessCallback(const void* ptr)
{
  Result result = Result::RESULT_OK;

  // Process tabs
  if(ptr == &tabs)
  {
    // If "Scripts" tab is selected
    if(tabs.GetSelectedTab() == 1u)
    {
      // Reinit SD card
      BSP_SD_Init();

      // Mount SD
      FRESULT res = f_mount(&SDFatFS, (TCHAR const*)SDPath, 0);
      DIR dir;

      // Open the directory
      if(res == FR_OK)
      {
        res = f_opendir(&dir, "Scripts");
      }

      uint32_t idx = 0u;

      if(res == FR_OK)
      {
        FILINFO fno;
        for(;;)
        {
          // Read a directory item
          res = f_readdir(&dir, &fno);
          // Break on error or end of dir
          if(res != FR_OK || fno.fname[0] == 0) break;
          // Add only script files for the current mode of operation. The
          // same filter is used by the open handler which finds the file by
          // its index in the directory.
          if(IsScriptFile(fno))
          {
            menu_items[idx].str.SetString(menu_items[idx].text, menu_items[idx].n, "%-19.19s%12lub", fno.fname, fno.fsize);
            idx++;
            // If menu is full - replace last item with a marker, otherwise the
            // rest of the files would be missing without any indication
            if(idx == NumberOf(menu_items))
            {
              menu_items[idx - 1u].str.SetString(menu_items[idx - 1u].text, menu_items[idx - 1u].n, "-- Too many files! --");
              break;
            }
          }
        }
        f_closedir(&dir);
      }
      // Fill menu_items
      for(uint32_t i = idx; i < NumberOf(menu_items); i++)
      {
        str[i][0] = '\0';
      }

      // Set menu items count
      menu.SetCount(idx);
      // Show menu
      menu.Show(100);
    }
    else
    {
      // If we have a program(compiled successfully)
      if(p_text != nullptr)
      {
        // Populate menu with global variables
        UpdateMenuStrings();
        menu.Show(100);
        tabs.SetSelectedTab(0u);
      }
      else // otherwise hide menu
      {
        menu.Hide();
      }
    }
  }
  // Process change box callback
  else if(ptr == &change_box)
  {
    // Update variable and strings only if user pressed "OK" button
    if(change_box.GetResult())
    {
      // Set variable value
      interpreter.SetGlobalVariableValue(change_box.GetId(), change_box.GetValue());
      // Update strings on display
      UpdateMenuStrings();
    }
  }
  // Process message box with an error
  else if(ptr == &msg_box)
  {
    // Release buffer in program sender after message box with an error cleared
    ReleaseOutputPointer();
  }
  else
  {
    ; // Do nothing - MISRA rule
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: UpdateMenuStrings function   *********************************
// *****************************************************************************
void GCodeGeneratorScr::UpdateMenuStrings(void)
{
  char var_str[24u] = {0};
  char val_str[24u] = {0};
  char units_str[8u] = {0};
  int32_t scaler = 1u;

  // Get total number of global variables
  uint32_t n = interpreter.GetGlobalVariablesCnt();

  uint32_t i = 0u;
  // Cycle to fill menu with variables
  for(; (i < n) && (i < NumberOf(menu_items) - 1); i++)
  {
    int var_val = 0;
    // Get variable value and description
    interpreter.GetGlobalVariableValue(i, var_val);
    GetGlobalVariableDescription(i, var_str, NumberOf(var_str));
    // Check if it enum
    if(IsGlobalVariableEnum(i))
    {
      GetGlobalVariableEnumValue(i, val_str, NumberOf(val_str), var_val);
      menu.CreateString(menu_items[i], var_str, val_str);
    }
    else
    {
      GetGlobalVariableScaler(i, scaler);
      GetGlobalVariableUnits(i, units_str, NumberOf(units_str));
      // Create menus string for value
      menu.CreateString(menu_items[i], var_str, grbl_comm.ValueToStringWithScalerAndUnits(val_str, NumberOf(val_str), var_val, scaler, units_str));
    }
  }
  // Check if we have space for Generate
  if((i == n) && (i < NumberOf(menu_items) - 1))
  {
    // Add Generate menu item
    menu.CreateString(menu_items[i], "Generate");
    // Set number of items in menu
    menu.SetCount(n + 1);
  }
  else
  {
    // Too many parameters to fit into the menu: show the ones that fit.
    // Generate is intentionally not added - the script can't be configured
    // fully, generating with invisible parameters would be misleading.
    // Without SetCount() the menu would keep the item count from the file
    // list, showing stale file entries after the parameters.
    menu.SetCount(i);
  }
}

// *****************************************************************************
// ***   Private: AllocateProgramBuffer   **************************************
// *****************************************************************************
char* GCodeGeneratorScr::AllocateProgramBuffer(uint32_t size)
{
  // Always release program buffer before allocate it again
  ReleaseProgramPointer();
  // Allocate memory for program
  p_text = new(std::nothrow) char[size];
  // If allocation is successful
  if(p_text != nullptr)
  {
    // Add null-terminator to the first element
    p_text[0] = '\0';
  }
  // Update free memory info
  Application::GetInstance().UpdateMemoryInfo();
  // Return result
  return p_text;
}

// *****************************************************************************
// ***   Private: AllocateCodeBuffer   *****************************************
// *****************************************************************************
uint32_t* GCodeGeneratorScr::AllocateCodeBuffer(uint32_t size)
{
  // Release previous buffer(if any)
  if(p_code != nullptr)
  {
    delete[] p_code;
    p_code = nullptr;
  }
  // Allocate memory for the compiled program: words keep it 4-byte aligned
  p_code = new(std::nothrow) uint32_t[(size + 3u) / 4u];
  // Update free memory info
  Application::GetInstance().UpdateMemoryInfo();
  // Return result
  return p_code;
}

// *****************************************************************************
// ***   Private: ReleaseProgramPointer   **************************************
// *****************************************************************************
void GCodeGeneratorScr::ReleaseProgramPointer()
{
  // Buffers are released in reverse order of allocation, so the heap stays in
  // one block. Output buffer lays after the compiled program: release it first.
  ReleaseOutputPointer();
  // Interpreter forgets both buffers
  interpreter.SetPgmBuffer(nullptr, 0);
  // If buffer for the compiled program was previously allocated
  if(p_code != nullptr)
  {
    // Delete previously allocated buffer
    delete[] p_code;
    // Set pointer to nullptr
    p_code = nullptr;
  }
  // If buffer was previously allocated
  if(p_text != nullptr)
  {
    // Delete previously allocated buffer
    delete[] p_text;
    // Set text to nullptr
    p_text = nullptr;
  }
  // Clear loaded script tab caption
  tabs.SetText(0u, "----", nullptr, Font_10x18::GetInstance());
  // Update free memory info
  Application::GetInstance().UpdateMemoryInfo();
}

// *****************************************************************************
// ***   Private: AllocateOutputBuffer   ***************************************
// *****************************************************************************
char* GCodeGeneratorScr::AllocateOutputBuffer(uint32_t& size)
{
  // Release previous allocated pointer(if any)
  ReleaseOutputPointer();
  // Allocate buffer by ProgramSender(it is null-terminated already)
  char *txt = ProgramSender::GetInstance().AllocateDataBuffer(size);
  // Set it as interpreter output
  out_buf = txt;
  out_size = size;
  out_pos = 0u;
  out_overflow = false;
  // Return pointer to buffer - may be used to check if allocation is successful
  return txt;
}

// *****************************************************************************
// ***   Private: ReleaseOutputPointer   ***************************************
// *****************************************************************************
void GCodeGeneratorScr::ReleaseOutputPointer()
{
  // Clear output pointer before the buffer is released
  out_buf = nullptr;
  // Release buffer in program sender after message box with an error cleared
  ProgramSender::GetInstance().ReleaseDataPointer();
}

// *****************************************************************************
// ***   Private: GetGlobalVariableCommentString   *****************************
// *****************************************************************************
bool GCodeGeneratorScr::GetGlobalVariableCommentString(uint32_t variable_idx, char* ptr, uint32_t n, uint32_t pos)
{
  const char* var_comment_ptr = nullptr;

  bool result = interpreter.GetGlobalVariableCommentPtr(variable_idx, var_comment_ptr);

  // If comment not found
  if(result)
  {
    uint32_t semicolon_cnt = 0u;
    // Find units start
    while((*var_comment_ptr != '\n') && (*var_comment_ptr != '\r') && (*var_comment_ptr != '\0') && (semicolon_cnt < pos))
    {
      if((*var_comment_ptr == ';')) semicolon_cnt++;
      var_comment_ptr++; // This pointer will set to next after semicolon character
    }

    // Skip any white spaces
    while((*var_comment_ptr == ' ') || (*var_comment_ptr == '\t')) var_comment_ptr++;

    // If it isn't line end
    if((*var_comment_ptr != '\n') && (*var_comment_ptr != '\r') && (*var_comment_ptr != '\0'))
    {
      // Cycle to copy variable name, but not more than passed buffer length
      for(uint32_t i = 0u; i < n; i++)
      {
        // If delimiter found
        if((var_comment_ptr[i] == ';') || (var_comment_ptr[i] == '\r') || (var_comment_ptr[i] == '\n') || (var_comment_ptr[i] == 0))
        {
          // Null-terminate buffer, set result and break the cycle
          ptr[i] = '\0';
          break;
        }
        // Copy character to buffer
        ptr[i] = var_comment_ptr[i];
      }
      // Null-terminate buffer if there more characters than provided buffer can hold
      if(n > 0) ptr[n-1] = '\0';
    }
    else
    {
      result = false;
    }
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: GetGlobalVariableDescription   *******************************
// *****************************************************************************
bool GCodeGeneratorScr::GetGlobalVariableDescription(uint32_t variable_idx, char* ptr, uint32_t n)
{
  bool result = GetGlobalVariableCommentString(variable_idx, ptr, n, 0u);

  if(result == false)
  {
    // Use variable name
    interpreter.GetGlobalVariableName(variable_idx, ptr, n);
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: GetGlobalVariableUnits   *************************************
// *****************************************************************************
bool GCodeGeneratorScr::GetGlobalVariableUnits(uint32_t variable_idx, char* ptr, uint32_t n)
{
  bool result = GetGlobalVariableCommentString(variable_idx, ptr, n, 2u);

  if(result == false)
  {
    // No units
    ptr[0] = '\0';
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: GetGlobalVariableEnumValue   *********************************
// *****************************************************************************
bool GCodeGeneratorScr::GetGlobalVariableEnumValue(uint32_t variable_idx, char* ptr, uint32_t n, uint32_t idx)
{
  bool result = GetGlobalVariableCommentString(variable_idx, ptr, n, 2u + idx);

  if((result == false) && (ptr != nullptr))
  {
    // No units
    ptr[0] = '\0';
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: GetGlobalVariableEnumCount   *********************************
// *****************************************************************************
int32_t GCodeGeneratorScr::GetGlobalVariableEnumCount(uint32_t variable_idx)
{
  int32_t result = 0u;
  // Count how many there enum items(if size 0 pointer isn't matter)
  while(GetGlobalVariableEnumValue(variable_idx, nullptr, 0, result))
  {
    result++;
  }
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: IsGlobalVariableEnum   ***************************************
// *****************************************************************************
bool GCodeGeneratorScr::IsGlobalVariableEnum(uint32_t variable_idx)
{
  int32_t scaler = 0;
  // Get units
  bool result = GetGlobalVariableScaler(variable_idx, scaler);
  // If it isn't ENUM
  if((result == true) && (scaler != 0)) result = false;
  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: GetGlobalVariableCommentNumber   *****************************
// *****************************************************************************
bool GCodeGeneratorScr::GetGlobalVariableCommentNumber(uint32_t variable_idx, int32_t& value, uint32_t pos)
{
  const char* var_comment_ptr = nullptr;

  bool result = interpreter.GetGlobalVariableCommentPtr(variable_idx, var_comment_ptr);

  // If comment not found
  if(result)
  {
    uint32_t semicolon_cnt = 0u;
    // Find units start
    while((*var_comment_ptr != '\n') && (*var_comment_ptr != '\r') && (*var_comment_ptr != '\0') && (semicolon_cnt < pos))
    {
      if((*var_comment_ptr == ';')) semicolon_cnt++;
      var_comment_ptr++; // This pointer will set to next after semicolon_cnt character
    }

    // If it isn't line end
    if((*var_comment_ptr != '\n') && (*var_comment_ptr != '\r') && (*var_comment_ptr != '\0'))
    {
      // Convert string to number
      value = atoi(var_comment_ptr);
    }
    else
    {
      result = false;
    }
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: GetGlobalVariableScaler   ************************************
// *****************************************************************************
bool GCodeGeneratorScr::GetGlobalVariableScaler(uint32_t variable_idx, int32_t& scaler)
{
  bool result = GetGlobalVariableCommentNumber(variable_idx, scaler, 1u);

  if(result == false)
  {
    // Set scaler to 1
    scaler = 1;
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: GetGlobalVariableMinVal   ************************************
// *****************************************************************************
bool GCodeGeneratorScr::GetGlobalVariableMinVal(uint32_t variable_idx, int32_t& min)
{
  bool result = GetGlobalVariableCommentNumber(variable_idx, min, 3u);

  if(result == false)
  {
    // Set minimum value to -10000000
    min = -10000000;
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: GetGlobalVariableMaxVal   ************************************
// *****************************************************************************
bool GCodeGeneratorScr::GetGlobalVariableMaxVal(uint32_t variable_idx, int32_t& max)
{
  bool result = GetGlobalVariableCommentNumber(variable_idx, max, 4u);

  if(result == false)
  {
    // Set maximum value to 10000000
    max = 10000000;
  }

  // Return result
  return result;
}

// *****************************************************************************
// ***   Private: FormatError   ************************************************
// *****************************************************************************
void GCodeGeneratorScr::FormatError(char* buf, uint32_t n)
{
  const char* error_text = interpreter.GetErrorText();
  const char* line_ptr = interpreter.GetErrorLinePtr();

  // Output stopped because buffer is full
  if(out_overflow)
  {
    snprintf(buf, n, "Program result doesn't fit\ninto buffer");
  }
  else if(error_text == nullptr)
  {
    snprintf(buf, n, "Unknown error");
  }
  // Error without position in the program
  else if(line_ptr == nullptr)
  {
    snprintf(buf, n, "%s", error_text);
  }
  // Error, line number and the line up to the error position, each on its own
  // line of the message box. A long line shows its end: the error is there.
  else
  {
    int len = interpreter.GetErrorLineLen();
    const char* dots = "";
    if(len > ERROR_LINE_MAX)
    {
      dots = "...";
      line_ptr += len - (ERROR_LINE_MAX - 3);
      len = ERROR_LINE_MAX - 3;
    }
    snprintf(buf, n, "%s\nin line %d:\n%s%.*s", error_text, interpreter.GetErrorLine(), dots, len, line_ptr);
  }
}

// *****************************************************************************
// ***   Private: OutputCallback   *********************************************
// *****************************************************************************
bool GCodeGeneratorScr::OutputCallback(void* obj_ptr, const char* fmt, va_list args)
{
  GCodeGeneratorScr& ths = *static_cast<GCodeGeneratorScr*>(obj_ptr);
  bool result = true;

  // No buffer(script loading, variable reset) - output is discarded
  if(ths.out_buf != nullptr)
  {
    // Space left in the buffer, including null-terminator
    uint32_t space = ths.out_size - ths.out_pos;
    // Format text into the buffer
    int len = vsnprintf(&ths.out_buf[ths.out_pos], space, fmt, args);
    // Text must fit with its null-terminator
    result = (len >= 0) && ((uint32_t)len < space);
    if(result)
    {
      ths.out_pos += len;
    }
    else
    {
      ths.out_overflow = true;
    }
  }

  return result;
}

// *****************************************************************************
// ***   Private: GetAxisPos   *************************************************
// *****************************************************************************
template<uint8_t axis> bool GCodeGeneratorScr::GetAxisPos(void* obj_ptr, const int* args, int count, int& ret)
{
  // No arguments
  (void)obj_ptr;
  (void)args;
  (void)count;
  // Position in the units the controller reports
  ret = GrblComm::GetInstance().GetAxisPosition(axis);
  // Always successful
  return true;
}

// *****************************************************************************
// ***   Private: GetMetricAxisPos   *******************************************
// *****************************************************************************
template<uint8_t axis> bool GCodeGeneratorScr::GetMetricAxisPos(void* obj_ptr, const int* args, int count, int& ret)
{
  // No arguments
  (void)obj_ptr;
  (void)args;
  (void)count;
  // Position in um whatever the controller reports
  ret = GrblComm::GetInstance().ConvertUnitsToMetric(GrblComm::GetInstance().GetAxisPosition(axis));
  // Always successful
  return true;
}

// *****************************************************************************
// ***   Private: GetImperialAxisPos   *****************************************
// *****************************************************************************
template<uint8_t axis> bool GCodeGeneratorScr::GetImperialAxisPos(void* obj_ptr, const int* args, int count, int& ret)
{
  // No arguments
  (void)obj_ptr;
  (void)args;
  (void)count;
  // Position in 0.0001 inch whatever the controller reports
  ret = GrblComm::GetInstance().ConvertUnitsToImperial(GrblComm::GetInstance().GetAxisPosition(axis));
  // Always successful
  return true;
}

// *****************************************************************************
// ***   Private: IsLatheDiameterMode   ****************************************
// *****************************************************************************
bool GCodeGeneratorScr::IsLatheDiameterMode(void* obj_ptr, const int* args, int count, int& ret)
{
  // No arguments
  (void)obj_ptr;
  (void)args;
  (void)count;
  // 1 if the lathe X is in diameter(G7)
  ret = GrblComm::GetInstance().IsLatheDiameterMode() ? 1 : 0;
  // Always successful
  return true;
}

// *****************************************************************************
// ***   Private: HOST_FUNCTIONS   *********************************************
// *****************************************************************************
const LittleC::HostFunctionDesc GCodeGeneratorScr::HOST_FUNCTIONS[] =
{
  {"GetAxisPosX",         GetAxisPos<GrblComm::AXIS_X>},
  {"GetAxisPosY",         GetAxisPos<GrblComm::AXIS_Y>},
  {"GetAxisPosZ",         GetAxisPos<GrblComm::AXIS_Z>},
  {"GetMetricAxisPosX",   GetMetricAxisPos<GrblComm::AXIS_X>},
  {"GetMetricAxisPosY",   GetMetricAxisPos<GrblComm::AXIS_Y>},
  {"GetMetricAxisPosZ",   GetMetricAxisPos<GrblComm::AXIS_Z>},
  {"GetImperialAxisPosX", GetImperialAxisPos<GrblComm::AXIS_X>},
  {"GetImperialAxisPosY", GetImperialAxisPos<GrblComm::AXIS_Y>},
  {"GetImperialAxisPosZ", GetImperialAxisPos<GrblComm::AXIS_Z>},
  {"IsLatheDiameterMode", IsLatheDiameterMode}
};
const uint32_t GCodeGeneratorScr::HOST_FUNCTIONS_CNT = NumberOf(HOST_FUNCTIONS);

// *****************************************************************************
// ***   Private constructor   *************************************************
// *****************************************************************************
GCodeGeneratorScr::GCodeGeneratorScr() : msg_box(Application::GetInstance().GetMsgBox()),
                                         change_box(Application::GetInstance().GetChangeValueBox()) {};
