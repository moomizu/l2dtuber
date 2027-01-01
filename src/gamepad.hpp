#pragma once

// Reads the first connected Xbox-style controller (XInput). Sticks are -1..1 (right / up = +),
// with the usual dead zones already removed. Returns false if no controller is connected.
bool gamepad_read(float *lx, float *ly, float *rx, float *ry);
