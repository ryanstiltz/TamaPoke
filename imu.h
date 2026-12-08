#pragma once
#include <Arduino.h>

// QMI8658 6-axis IMU. The accelerometer counts steps and steers the tilt games;
// the gyroscope (fork) is switched on only while a motion game needs it.
bool imuBegin();                                   // false if the chip is not found
bool imuPresent();                                 // true if QMI8658 responded at boot
void imuSetEnabled(bool on);                       // powers accelerometer up or down
bool imuReadAccel(float &x, float &y, float &z);   // in g; false when off or no new sample ready
bool imuSetGyro(bool on);                          // fork: gyroscope on/off (also needs imuSetEnabled)
bool imuReadGyro(float &x, float &y, float &z);    // fork: in deg/s; false when off
