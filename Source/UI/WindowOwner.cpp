#include "WindowOwner.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

namespace flowermachine
{

void keepAbove (juce::Component& window, juce::Component& owner)
{
   #if JUCE_WINDOWS
    const auto handle = (HWND) window.getWindowHandle();
    const auto ownerHandle = (HWND) owner.getWindowHandle();   // that of the window it is in

    if (handle != nullptr && ownerHandle != nullptr && handle != ownerHandle)
        SetWindowLongPtrW (handle, GWLP_HWNDPARENT, (LONG_PTR) ownerHandle);
   #else
    juce::ignoreUnused (window, owner);
   #endif
}

} // namespace flowermachine
