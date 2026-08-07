#include <QtCore/qglobal.h>
#include <QtCore/qconfig.h>
#if QT_VERSION < QT_VERSION_CHECK(5,5,1)
#error "QT_VERSION is less than 5.5.1"
#endif
int main() { return 0; }
