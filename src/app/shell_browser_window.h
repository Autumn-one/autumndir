#pragma once

#include <objbase.h>
#include <exdisp.h>

namespace pulse::app {

inline bool IsEmbeddedShellBrowser(IWebBrowser2& browser) {
    VARIANT_BOOL top_level = VARIANT_TRUE;
    return browser.get_TopLevelContainer(&top_level) == S_OK && top_level == VARIANT_FALSE;
}

} // namespace pulse::app
