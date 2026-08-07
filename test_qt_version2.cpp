#include <QtCore/qglobal.h>
#include <QtCore/qconfig.h>
#include <iostream>
int main() {
    std::cout << "QT_VERSION: " << QT_VERSION << std::endl;
    std::cout << "QT_VERSION_CHECK(5,5,1): " << QT_VERSION_CHECK(5,5,1) << std::endl;
    std::cout << "QT_VERSION >= QT_VERSION_CHECK(5,5,1): " << (QT_VERSION >= QT_VERSION_CHECK(5,5,1)) << std::endl;
    return (QT_VERSION < QT_VERSION_CHECK(5,5,1)) ? 1 : 0;
}
