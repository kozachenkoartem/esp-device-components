#include "device_web/default_page.hpp"

namespace device_web {
namespace {
extern const unsigned char kPageStart[] asm("_binary_device_management_html_start");
extern const unsigned char kPageEnd[] asm("_binary_device_management_html_end");
extern const unsigned char kStyleStart[] asm("_binary_device_style_css_start");
extern const unsigned char kStyleEnd[] asm("_binary_device_style_css_end");
}
std::string_view default_page()
{
    return {reinterpret_cast<const char*>(kPageStart), static_cast<size_t>(kPageEnd - kPageStart - 1)};
}
std::string_view default_stylesheet()
{
    return {reinterpret_cast<const char*>(kStyleStart), static_cast<size_t>(kStyleEnd - kStyleStart - 1)};
}
}
