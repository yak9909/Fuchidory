// Fuchidory - After Effects effect: parameter ids and plugin constants.
#pragma once

#define FD_NAME          "Fuchidory"
#define FD_MATCH_NAME    "YK Fuchidory"
#define FD_CATEGORY      "Fuchidory"
#define FD_DESCRIPTION   "Border / outline effect (layer style stroke, extended)."
#define FD_MAJOR_VERSION 0
#define FD_MINOR_VERSION 1
#define FD_BUG_VERSION   0
#define FD_BUILD_VERSION 1

enum { FD_MAX_STOPS = 16 };

// Parameter indices (also used as disk ids: never reorder or reuse, only append).
enum {
  P_INPUT = 0,
  // stroke
  P_POSITION, P_SIZE, P_DISTANCE, P_BLUR, P_OVERLAP, P_JOIN, P_MITER, P_AA,
  // colour
  P_COLOR_TOPIC, P_FILL, P_COLOR, P_INTERP, P_GSHAPE, P_RAD_CENTER, P_LOOPS, P_LOOP_OFF, P_LOOP_SEAM, P_ALONG_BASE, P_ALONG_FIT,
  P_LINE_ORDER, P_ACROSS_REPEAT, P_LIN_CENTER, P_LIN_ANGLE, P_LIN_WIDTH, P_REVERSE,
  P_STOPS_TOPIC, P_STOP_COUNT,
  P_STOP_FIRST,                                   // FD_MAX_STOPS x (topic, colour, opacity, location, midpoint, end)
  P_COLOR_END = P_STOP_FIRST + FD_MAX_STOPS * 6,  // end of the stops topic
  P_COLOR_TOPIC_END,
  // trim
  P_TRIM_TOPIC, P_TRIM_ON, P_TRIM_START, P_TRIM_END, P_TRIM_OFF, P_TRIM_MULTI, P_TRIM_ORDER, P_TRIM_ANGLE, P_TRIM_DIR, P_CAP, P_CAP_SQUASH, P_TRIM_TOPIC_END,
  // dash
  P_DASH_TOPIC, P_DASH_ON, P_DASH_LEN, P_DASH_GAP, P_DASH_OFF, P_DASH_FIT, P_DASH_TOPIC_END,
  // polygonize
  P_POLY_TOPIC, P_POLY_ON, P_POLY_SIMPLIFY, P_POLY_CORNER, P_POLY_DETAIL, P_POLY_ROUGH, P_POLY_MOTION, P_POLY_SPEED, P_POLY_HOLD, P_POLY_SEED, P_POLY_TOPIC_END,
  // halftone
  P_HT_TOPIC, P_HT_ON, P_HT_SHAPE, P_HT_CELL, P_HT_ANGLE, P_HT_SHAPE_ROT, P_HT_TOPIC_END,
  // detection
  P_DETECT_TOPIC, P_THRESH, P_SMOOTH, P_DETECT_TOPIC_END,
  // composite
  P_COMP_TOPIC, P_COMP_MODE, P_BORDER_OP, P_SRC_OP, P_COMP_TOPIC_END,
  P_NUM_PARAMS
};

// one stop's parameters: P_STOP_FIRST + k * 6 + {0: topic, 1: colour, 2: opacity, 3: location, 4: midpoint, 5: topic end}
inline int stopParam(int k, int field) { return P_STOP_FIRST + k * 6 + field; }
