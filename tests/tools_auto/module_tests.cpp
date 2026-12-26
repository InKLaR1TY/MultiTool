#include "test.h"
#include "web/module.h"

namespace mt::automation { web::Module module(); }

using namespace mt;

MT_TEST(every_operation_belongs_to_a_page) {
    for (const auto& [name, operation] : automation::module().operations) MT_CHECK(name.starts_with("auto.") || name.starts_with("media.download."));
}
