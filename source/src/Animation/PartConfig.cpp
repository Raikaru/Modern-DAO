// The original translation unit of the object 0x007F5C40..0x007F6370: the look-at part settings read from the
// 2DA table 0xE5 and their degree tuning. Its statics follow PartLookAtController's object in .bss (0x00C39098..
// 0x00C39184, right before MapLocation's ECDynArray<MapLocationConnection>::s_default), and its one dynamic
// initializer (0x00AD3590) has its own .CRT$XCU block, apart from LookAt's object (0x006C9E40).

#include "PCH/GamePCH.h"
#include <algorithm>
#include "CClientExoApp.h"
#include "LookAt.h"

extern CRules *g_rules;

// FUNCTION: 0x007F5C40
void LookAt::PartConfig::Load(C2DASource *gdaTable, unsigned int rowId)
{
    gdaTable->GetIntByRowId(rowId, 0xe7e6a1ac, &centreRow);
    gdaTable->GetIntByRowId(rowId, 0xbdcc8db6, &upRow);
    gdaTable->GetIntByRowId(rowId, 0x351a7c8, &downRow);
    gdaTable->GetFloatByRowId(rowId, 0xdb26d384, &minSpeed);
    gdaTable->GetFloatByRowId(rowId, 0xb5a85ae, &maxSpeed);
    gdaTable->GetFloatByRowId(rowId, 0xd7c2bef0, &slowCos);
    gdaTable->GetFloatByRowId(rowId, 0x2f08bee7, &fastCos);
    gdaTable->GetFloatByRowId(rowId, 0x7e06fd39, &maxAllowedYaw);
    gdaTable->GetFloatByRowId(rowId, 0xdd4f889a, &maxAllowedPitch);
    gdaTable->GetFloatByRowId(rowId, 0x926b199e, &minAnimYaw);
    gdaTable->GetFloatByRowId(rowId, 0xa4877bf, &maxAnimYaw);
    gdaTable->GetFloatByRowId(rowId, 0xdaf76ae3, &minAnimPitch);
    gdaTable->GetFloatByRowId(rowId, 0xc04d2885, &maxAnimPitch);

    const double kRadiansPerDegree = 3.14159f / 180.0f;
    minSpeed *= kRadiansPerDegree;
    maxSpeed *= kRadiansPerDegree;
    maxAllowedYaw *= kRadiansPerDegree;
    maxAllowedPitch *= kRadiansPerDegree;
    minAnimYaw *= kRadiansPerDegree;
    maxAnimYaw *= kRadiansPerDegree;
    minAnimPitch *= kRadiansPerDegree;
    maxAnimPitch *= kRadiansPerDegree;
    slowCos *= kRadiansPerDegree;
    fastCos *= kRadiansPerDegree;
    slowCos = cosf(slowCos * 0.5);
    fastCos = cosf(fastCos * 0.5);

    maxAllowedYaw = (std::min)(maxAnimYaw, (std::max)(0.0f, maxAllowedYaw));
    maxAllowedYaw = (std::min)(-minAnimYaw, (std::max)(0.0f, maxAllowedYaw));
    maxAllowedPitch = (std::min)(maxAnimPitch, (std::max)(0.0f, maxAllowedPitch));
    maxAllowedPitch = (std::min)(-minAnimPitch, (std::max)(0.0f, maxAllowedPitch));
}

// FUNCTION: 0x007F5FB0
void __cdecl LookAt::ApplyDegreeTuning()
{
    if (s_degreeTuningEnabled != 0)
    {
        const double kRadiansPerDegree = 3.14159f / 180.0f;
        s_partConfigs[0].minSpeed = s_limitsRadians[0] * kRadiansPerDegree;
        s_partConfigs[0].maxSpeed = s_limitsRadians[1] * kRadiansPerDegree;
        s_partConfigs[0].slowCos = cosf(s_limitsRadians[2] * kRadiansPerDegree * 0.5);
        s_partConfigs[0].fastCos = cosf(s_limitsRadians[3] * kRadiansPerDegree * 0.5);
        s_partConfigs[0].maxAllowedYaw = s_limitsRadians[4] * kRadiansPerDegree;
        s_partConfigs[0].maxAllowedPitch = s_limitsRadians[5] * kRadiansPerDegree;

        s_partConfigs[1].minSpeed = s_limitsRadians[6] * kRadiansPerDegree;
        s_partConfigs[1].maxSpeed = s_limitsRadians[7] * kRadiansPerDegree;
        s_partConfigs[1].slowCos = cosf(s_limitsRadians[8] * kRadiansPerDegree * 0.5);
        s_partConfigs[1].fastCos = cosf(s_limitsRadians[9] * kRadiansPerDegree * 0.5);
        s_partConfigs[1].maxAllowedYaw = s_limitsRadians[10] * kRadiansPerDegree;
        s_partConfigs[1].maxAllowedPitch = s_limitsRadians[11] * kRadiansPerDegree;

        s_partConfigs[2].minSpeed = s_limitsRadians[12] * kRadiansPerDegree;
        s_partConfigs[2].maxSpeed = s_limitsRadians[13] * kRadiansPerDegree;
        s_partConfigs[2].slowCos = cosf(s_limitsRadians[14] * kRadiansPerDegree * 0.5);
        s_partConfigs[2].fastCos = cosf(s_limitsRadians[15] * kRadiansPerDegree * 0.5);
        s_partConfigs[2].maxAllowedYaw = s_limitsRadians[16] * kRadiansPerDegree;
        s_partConfigs[2].maxAllowedPitch = s_limitsRadians[17] * kRadiansPerDegree;
    }
}

// FUNCTION: 0x007F6170
void __cdecl LookAt::ComputeLimitsInDegrees()
{
    const double kDegreesPerRadian = 180.0f / 3.14159f;
    s_limitsRadians[0] = s_partConfigs[0].minSpeed * kDegreesPerRadian;
    s_limitsRadians[1] = s_partConfigs[0].maxSpeed * kDegreesPerRadian;
    s_limitsRadians[2] = acosf(s_partConfigs[0].slowCos) * kDegreesPerRadian * 2.0;
    s_limitsRadians[3] = acosf(s_partConfigs[0].fastCos) * kDegreesPerRadian * 2.0;
    s_limitsRadians[4] = s_partConfigs[0].maxAllowedYaw * kDegreesPerRadian;
    s_limitsRadians[5] = s_partConfigs[0].maxAllowedPitch * kDegreesPerRadian;

    s_limitsRadians[6] = s_partConfigs[1].minSpeed * kDegreesPerRadian;
    s_limitsRadians[7] = s_partConfigs[1].maxSpeed * kDegreesPerRadian;
    s_limitsRadians[8] = acosf(s_partConfigs[1].slowCos) * kDegreesPerRadian * 2.0;
    s_limitsRadians[9] = acosf(s_partConfigs[1].fastCos) * kDegreesPerRadian * 2.0;
    s_limitsRadians[10] = s_partConfigs[1].maxAllowedYaw * kDegreesPerRadian;
    s_limitsRadians[11] = s_partConfigs[1].maxAllowedPitch * kDegreesPerRadian;

    s_limitsRadians[12] = s_partConfigs[2].minSpeed * kDegreesPerRadian;
    s_limitsRadians[13] = s_partConfigs[2].maxSpeed * kDegreesPerRadian;
    s_limitsRadians[14] = acosf(s_partConfigs[2].slowCos) * kDegreesPerRadian * 2.0;
    s_limitsRadians[15] = acosf(s_partConfigs[2].fastCos) * kDegreesPerRadian * 2.0;
    s_limitsRadians[16] = s_partConfigs[2].maxAllowedYaw * kDegreesPerRadian;
    s_limitsRadians[17] = s_partConfigs[2].maxAllowedPitch * kDegreesPerRadian;
}

// FUNCTION: 0x007F62F0
void LookAt::EnsureConfigsLoaded()
{
    if (s_configsLoaded == 0)
    {
        C2DASource *gdaTable = g_rules->gdaStore->FindTable(0xe5);
        if (gdaTable != 0)
        {
            for (unsigned int row = 0; row < 3; ++row)
                s_partConfigs[row].Load(gdaTable, row);
            s_configsLoaded = 1;
        }
        ComputeLimitsInDegrees();
    }
}

// FUNCTION: 0x007F6350
LookAt::PartConfig *__cdecl LookAt::GetPartConfig(int row)
{
    EnsureConfigsLoaded();
    return &s_partConfigs[row];
}

unsigned char LookAt::s_configsLoaded = 0;

unsigned char LookAt::s_degreeTuningEnabled = 0;

float LookAt::s_limitsRadians[18];

// FUNCTION: 0x00AD3590 `dynamic initializer for 'LookAt::s_partConfigs''
LookAt::PartConfig LookAt::s_partConfigs[3];