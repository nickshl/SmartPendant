//******************************************************************************
//  @file Tetris.h
//  @author Nicolai Shlapunov
//
//  @details Application: Tetris Application Class, header
//
//  @copyright Copyright (c) 2017, Devtronic & Nicolai Shlapunov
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

#ifndef Tetris_h
#define Tetris_h

// *****************************************************************************
// ***   Includes   ************************************************************
// *****************************************************************************
#include "DevCore.h"

#include "InputDrv.h"

// *****************************************************************************
// ***   Local const variables   ***********************************************
// *****************************************************************************

// *****************************************************************************
// ***   Defines   *************************************************************
// *****************************************************************************
// Bucket width(with border)
static const int32_t WIDTH = 12;
// Bucket height(with low border)
static const int32_t HEIGHT = 24;
// Cube size in pixels
static const int32_t CUBE_SIZE = 16;

// Colors for shapes
static const color_t colors[8] = {COLOR_BLACK, COLOR_RED, COLOR_GREEN, COLOR_BLUE, COLOR_MAGENTA, COLOR_YELLOW, COLOR_CYAN, COLOR_DARKGREY};

// *****************************************************************************
// ***   Application Class   ***************************************************
// *****************************************************************************
class Tetris : public AppTask
{
  public:
    // *************************************************************************
    // ***   Get Instance   ****************************************************
    // *************************************************************************
    static Tetris& GetInstance(void);

    // *************************************************************************
    // ***   Tetris Setup   ****************************************************
    // *************************************************************************
    virtual Result Setup();

    // *************************************************************************
    // ***   Tetris Loop   *****************************************************
    // *************************************************************************
    virtual Result Loop();

  private:
    // Game over flag
    bool game_over = false;
    // Round flag
    bool round = true;
    // drop flag
    bool drop = false;
    // State of the random number generator, never zero(see Random())
    uint32_t random_state = 1u;

    // Input driver instance
    InputDrv& input_drv = InputDrv::GetInstance();

    // Display driver instance
    DisplayDrv& display_drv = DisplayDrv::GetInstance();
    // Sound driver instance
    SoundDrv& sound_drv = SoundDrv::GetInstance();

    // *************************************************************************
    // ***   Private: Random function   ****************************************
    // *************************************************************************
    // * xorshift32(G. Marsaglia, 2003). Replaces rand(): newlib allocates the
    // * rand() state on the first call, and that allocation can fail(see
    // * CLAUDE.md).
    uint32_t Random();

    // *************************************************************************
    // ** Private constructor. Only GetInstance() allow to access this class. **
    // *************************************************************************
    Tetris() : AppTask(APPLICATION_TASK_STACK_SIZE, APPLICATION_TASK_PRIORITY,
                       "Tetris") {};
};

// *****************************************************************************
// ***   TetrisShape Class   ***************************************************
// *****************************************************************************
class TetrisShape : public VisObject
{
  public:
    // *************************************************************************
    // ***   Constructor   *****************************************************
    // *************************************************************************
    TetrisShape();

    // *************************************************************************
    // ***   RotateShape   *****************************************************
    // *************************************************************************
    void RotateShape(int8_t dir);

    // *************************************************************************
    // ***   MoveShape   *******************************************************
    // *************************************************************************
    void MoveShape(int8_t x, int8_t y, bool is_delta = false);

    // *************************************************************************
    // ***   DrawShapeIntoBuffer   *********************************************
    // *************************************************************************
    void DrawShapeIntoBuffer(uint8_t * buf, int32_t width, int32_t height);

    // *************************************************************************
    // ***   CheckShapeCollisionIntoBuffer   ***********************************
    // *************************************************************************
    bool CheckShapeCollisionIntoBuffer(uint8_t * buf, int32_t width, int32_t height);

    // *************************************************************************
    // ***   PopulateShapeArray   **********************************************
    // *************************************************************************
    void PopulateShapeArray(uint8_t shape_type, uint8_t color_idx);

    // *************************************************************************
    // ***   PopulateShapeArray   **********************************************
    // *************************************************************************
    void PopulateShapeArray(TetrisShape& shape);

    // *************************************************************************
    // ***   Put line in buffer   **********************************************
    // *************************************************************************
#if defined(USE_UPDATE_TOP_BOTTOM)
    virtual void DrawInBufW(color_t* buf, int32_t n, int32_t line, int32_t start_x);
#endif

    // *************************************************************************
    // ***   Put line in buffer   **********************************************
    // *************************************************************************
#if defined(USE_UPDATE_LEFT_RIGHT)
    virtual void DrawInBufH(color_t* buf, int32_t n, int32_t column, int32_t start_y) {};
#endif

    // *************************************************************************
    // ***   Invalidate Object Area   ******************************************
    // *************************************************************************
    virtual void InvalidateObjArea(bool force = false);

  private:
    // Current shape
    bool shapeArray[4*4] = {false};
    // Current number of shape
    int8_t shapeNum = 0;
    // Current rotation index of shape
    int8_t shapeRotate = 0;
    // Current rotation index of shape
    int8_t shapeColorIdx = 0;

    // Shape X position on screen
    int8_t shapeTopLeftX = 0;
    // Shape Y position on screen
    int8_t shapeTopLeftY = 0;

    // Static array contains all shapes
    static const bool shapesArray[7][4*4];
    // Static shape rotating matrixes
    static const int8_t shapeRtArray[4][4*4];
};

// *****************************************************************************
// ***   TetrisBucket Class   **************************************************
// *****************************************************************************
class TetrisBucket : public VisObject
{
  public:
    // *************************************************************************
    // ***   Constructor   *****************************************************
    // *************************************************************************
    TetrisBucket();

    // *************************************************************************
    // ***   CheckShapeCollisionIntoBucket   ***********************************
    // *************************************************************************
    bool CheckShapeCollisionIntoBucket(TetrisShape& ts);

    // *************************************************************************
    // ***   PutShapeIntoBucket   **********************************************
    // *************************************************************************
    void PutShapeIntoBucket(TetrisShape& ts);

    // *************************************************************************
    // ***   RemoveFullLines   *************************************************
    // *************************************************************************
    void RemoveFullLines();

    // *************************************************************************
    // ***   InitBucket   ******************************************************
    // *************************************************************************
    void InitBucket();

    // *************************************************************************
    // ***   GetScore   ********************************************************
    // *************************************************************************
    uint32_t GetScore() {return score;}

    // *************************************************************************
    // ***   Put line in buffer   **********************************************
    // *************************************************************************
#if defined(USE_UPDATE_TOP_BOTTOM)
    virtual void DrawInBufW(color_t* buf, int32_t n, int32_t line, int32_t start_x);
#endif

    // *************************************************************************
    // ***   Put line in buffer   **********************************************
    // *************************************************************************
#if defined(USE_UPDATE_LEFT_RIGHT)
    virtual void DrawInBufH(color_t* buf, int32_t n, int32_t column, int32_t start_y) {};
#endif

private:
  // Bucket buffer
  uint8_t bucket[WIDTH*HEIGHT] = {0U};
  // Score. Calculated in bucket, in function RemoveFullLines().
  uint32_t score = 0U;

  // ***************************************************************************
  // ***   Copy from end to start(for overlapped blocks)   *********************
  // ***************************************************************************
  static void memcpyback(uint8_t * dst, uint8_t * src, int32_t num);
};

#endif
