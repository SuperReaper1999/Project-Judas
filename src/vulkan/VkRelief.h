#pragma once
namespace JudasVulkan {
#ifdef JUDAS_VULKAN
bool CanCapturePatches();
unsigned CapturePatches(unsigned first, unsigned count, int base, bool indexed);
#else
inline bool CanCapturePatches(){return false;}
inline unsigned CapturePatches(unsigned,unsigned,int,bool){return 0;}
#endif
}
