#pragma once
#ifdef __ANDROID__
#include <string>
// Java callbacks publish only an atomic observation; audio devices remain owned
// and started/stopped on the ordinary engine thread. The final audio mix
// reads this flag without changing voices or accumulating delayed one-shots.
bool AndroidAudioFocused();
bool AndroidVibration(int amplitude,int milliseconds);
// Length-delimited bytes preserve NUL and supplementary characters across JNI.
std::string AndroidCreateText(const std::string& text, const std::string& title);
// Fixed operations and ASCII identifiers only. Android returns a small JSON observation.
std::string AndroidAccess(const std::string& operation,const std::string& name);
#endif
