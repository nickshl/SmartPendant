//******************************************************************************
//  @file MsgBox.h
//  @author Nicolai Shlapunov
//
//  @details MsgBox: User MsgBox Class, header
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

#ifndef MsgBox_h
#define MsgBox_h

// *****************************************************************************
// ***   Includes   ************************************************************
// *****************************************************************************
#include "DevCore.h"

#include "InputDrv.h"

// *****************************************************************************
// ***   Defines   *************************************************************
// *****************************************************************************
#define BG_Z (100)

// *****************************************************************************
// ***   MsgBox Class   ********************************************************
// *****************************************************************************
class MsgBox
{
  public:
    // *************************************************************************
    // ***   Public: Constructor   *********************************************
    // *************************************************************************
    MsgBox() {};

    // *************************************************************************
    // ***   Public: Setup function   ******************************************
    // *************************************************************************
    Result Setup(const char* title, const char* text, uint8_t title_scale = 2u);

    // *************************************************************************
    // ***   Public: SetLeftButton function   **********************************
    // *************************************************************************
    // * Label of the left button, "" - no left button. Setup() sets
    // * "Continue": call it between Setup() and Show().
    void SetLeftButton(const char* label);

    // *************************************************************************
    // ***   Public: SetRightButton function   *********************************
    // *************************************************************************
    // * Label of the right button, "" - no right button. Setup() sets
    // * "Cancel": call it between Setup() and Show().
    void SetRightButton(const char* label);

    // *************************************************************************
    // ***   Set callback function   *******************************************
    // *************************************************************************
    void SetCallback(AppTask* task, CallbackPtr func = nullptr, void* param = nullptr);

    // *************************************************************************
    // ***   Public: SetModal function   ***************************************
    // *************************************************************************
    void SetModal(bool in_modal) {modal = in_modal;}

    // *************************************************************************
    // ***   Public: Show   ****************************************************
    // *************************************************************************
    Result Show(uint32_t z);

    // *************************************************************************
    // ***   Public: Hide   ****************************************************
    // *************************************************************************
    Result Hide();

    // *************************************************************************
    // ***   Public: IsShow   **************************************************
    // *************************************************************************
    bool IsShow() {return list.IsShow();}

    // *************************************************************************
    // ***   Public: GetValue   ************************************************
    // *************************************************************************
    Result GetResult() {return selection;}

  private:
    static const uint8_t BORDER_W = 4u;

    // Callback function pointer
    AppTask* callback_task = nullptr;
    CallbackPtr callback_func = nullptr;
    void* callback_param = nullptr;

    // If this flag set - there won't be any buttons to close dialog.
    // Resets in Setup() function.
    bool modal = false;

    // Result variable
    Result selection = Result::ERR_CANCEL;

    // List that contains all menu elements
    VisList list;

    // Box around
    Box box;
    // Box around
    ShadowBox shadowbox;

    // Strings for caption and text
    String msg_box_caption;
    MultiLineString msg_box_text;

    // Soft Buttons
    UiButton left_btn;
    UiButton right_btn;

    // Display driver instance
    DisplayDrv& display_drv = DisplayDrv::GetInstance();

    // Encoder callback entry
    InputDrv::CallbackListEntry enc_cble;
    // Button callback entry
    InputDrv::CallbackListEntry btn_cble;

    // *************************************************************************
    // ***   Private: ProcessEncoderCallback function   ************************
    // *************************************************************************
    static Result ProcessEncoderCallback(MsgBox* obj_ptr, void* ptr) {return Result::RESULT_OK;}

    // *************************************************************************
    // ***   Private: ProcessButtonCallback function   *************************
    // *************************************************************************
    static Result ProcessButtonCallback(MsgBox* obj_ptr, void* ptr);
};

#endif
