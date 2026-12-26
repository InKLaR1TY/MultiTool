#include "page.h"

namespace mt::web {

bool allowedPage(std::wstring_view uri) { return uri == pageAddress; }

}
