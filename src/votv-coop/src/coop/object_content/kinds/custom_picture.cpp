// coop/object_content/kinds/custom_picture.cpp -- the custom picture kind's lifecycle for the object-content lane (see
// custom_picture.h): the cases its boot selftest runs and what a world change drops.

#include "coop/object_content/kinds/custom_picture.h"
#include "custom_picture_detail.h"

namespace coop::object_content::custom_picture {

void SelfTest(const std::function<void(bool, const char*)>& check) {
    want::SelfTest(check);
    store::SelfTest(check);
}

void OnWorldChange() {
    want::Clear();
    store::Clear();
}

}  // namespace coop::object_content::custom_picture
