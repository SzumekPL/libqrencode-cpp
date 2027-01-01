#include <qrencode.hpp>

int main()
{
    const auto code = qr::encode("find_package works", qr::EcLevel::M);
    return code && code->width() == 25 ? 0 : 1;
}
