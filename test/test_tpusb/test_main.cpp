#include <unity.h>

#include "tests.h"

void setUp() {}
void tearDown() {}

int main()
{
    UNITY_BEGIN();
    runProtocolTests();
    runLinkTests();
    runManagementTests();
    runBootloaderTests();
    runNetworkTests();
    runKnxIpTests();
    runModeTests();
    runNcmTests();
    return UNITY_END();
}
