#include "campaign/smoke.h"
#include "campaign/interaction.h"

int main()
{
    if (!dao::vita::campaign::smokeTest()) return 1;
    return dao::vita::campaign::interactionSmokeTest() ? 0 : 2;
}
