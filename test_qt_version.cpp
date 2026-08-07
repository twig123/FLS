#include <QtCore/qglobal.h>
#include <QtCore/qconfig.h>
int main() {
#if (QT_VERSION < QT_VERSION_CHECK(5,5,1))
    return 1;
#else
    return 0;
#endif
}
