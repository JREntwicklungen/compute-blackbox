// SPDX-License-Identifier: GPL-3.0-only

// Two bits per voice, from kick in the least significant bits to crash.
#define BD(v) ((v) << 0)
#define SD(v) ((v) << 2)
#define PC(v) ((v) << 4)
#define LT(v) ((v) << 6)
#define HT(v) ((v) << 8)
#define CH(v) ((v) << 10)
#define OH(v) ((v) << 12)
#define CY(v) ((v) << 14)

.factory_hits = {
    // Straight
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, CH(1), 0,
    BD(2) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, CH(1), 0,
    // Rock
    BD(3) | CH(2) | CY(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, BD(2) | CH(1), 0,
    BD(2) | CH(2), 0, BD(2) | CH(1), 0,
    SD(3) | CH(2), 0, CH(1), 0,
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, BD(2) | CH(1), 0,
    BD(2) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), HT(1), BD(2) | OH(2), HT(3),
    // HardRock
    BD(3) | CY(3), 0, BD(2) | CH(2), 0,
    SD(3) | CH(3), 0, CH(2), BD(2),
    BD(3) | CH(3), 0, BD(2) | CH(2), 0,
    SD(3) | CH(3), 0, OH(2), 0,
    BD(3) | CH(3), 0, BD(2) | CH(2), 0,
    SD(3) | CH(3), 0, BD(2) | CH(2), 0,
    CH(3), BD(2), BD(3) | CH(2), 0,
    SD(3) | CH(3), 0, HT(2), LT(3),
    // Punk
    BD(3) | CY(2), 0, BD(2) | CH(1), 0,
    SD(3) | CH(3), 0, CH(2), 0,
    BD(3) | CH(2), 0, BD(2) | CH(2), BD(1),
    SD(3) | CH(3), 0, OH(2), 0,
    BD(3) | CH(2), 0, CH(2), BD(2),
    SD(3) | CH(3), 0, BD(2) | CH(1), 0,
    BD(3) | CH(2), BD(2), CH(2), 0,
    SD(3) | CH(3), 0, SD(2), OH(2),
    // HalfTime
    BD(3) | CY(2), 0, CH(1), BD(2),
    CH(2), 0, BD(2) | CH(1), 0,
    SD(3) | CH(3), 0, CH(1), 0,
    CH(2), BD(2), OH(2), 0,
    BD(3) | CH(3), 0, CH(1), BD(2),
    CH(2), 0, CH(1), SD(1),
    SD(3) | CH(3), 0, CH(1), BD(2),
    BD(2) | CH(2), 0, HT(1), LT(2),
    // Stoner
    BD(3) | CY(2), 0, 0, BD(2),
    SD(3), 0, OH(1), 0,
    0, 0, BD(3) | CH(2), 0,
    SD(3), 0, 0, 0,
    BD(3) | CH(2), 0, 0, 0,
    SD(3), 0, 0, BD(2),
    0, BD(3), OH(2), 0,
    SD(3), 0, LT(2), 0,
    // D-Beat
    BD(3) | CY(2), 0, SD(3) | CH(2), BD(2),
    CH(3), BD(2), SD(3) | CH(2), 0,
    BD(3) | CH(3), 0, SD(3) | CH(2), BD(2),
    CH(3), BD(2), SD(3) | OH(2), 0,
    BD(3) | CH(3), 0, SD(3) | CH(2), BD(2),
    CH(3), BD(2), SD(3) | CH(2), 0,
    BD(3) | CH(3), 0, SD(3) | CH(2), BD(2),
    CH(3), BD(2), SD(3) | OH(2), BD(1),
    // Thrash
    BD(3) | CY(2), BD(2), SD(3) | CH(2), 0,
    BD(3) | CH(3), 0, SD(3) | CH(2), BD(2),
    BD(3) | CH(3), BD(2), SD(3) | CH(2), 0,
    BD(3) | CH(3), 0, SD(3) | OH(2), 0,
    BD(3) | CH(3), BD(2), SD(3) | CH(2), 0,
    BD(3) | CH(3), 0, SD(3) | CH(2), 0,
    BD(3) | CH(3), BD(2), SD(3) | CH(2), BD(2),
    BD(3) | CH(3), BD(2), SD(3) | CH(2), SD(2),
    // DoubleBD
    BD(3) | CY(2), BD(2), BD(2) | CH(1), BD(2),
    BD(3) | SD(3) | CH(2), BD(2), BD(2) | CH(1), BD(2),
    BD(3) | CH(2), BD(2), BD(2) | CH(1), BD(2),
    BD(3) | SD(3) | CH(2), BD(2), BD(2) | OH(1), BD(2),
    BD(3) | CH(3), BD(2), BD(2) | CH(1), BD(2),
    BD(3) | SD(3) | CH(2), BD(2), BD(2) | CH(1), BD(2),
    BD(3) | CH(2), BD(2), BD(2) | CH(1), BD(2),
    BD(3) | SD(3) | CH(2), BD(2) | HT(1), BD(2) | HT(2), BD(2) | LT(2),
    // Blast
    BD(3) | CY(2), SD(3), BD(2) | CH(2), SD(2),
    BD(3) | CH(3), SD(3), BD(2) | CH(2), SD(2),
    BD(3) | CH(3), SD(3), BD(2) | CH(2), SD(2),
    BD(3) | CH(3), SD(3), BD(2) | OH(2), SD(3),
    // Bleep — four bars at 32 steps per bar. Each line spans one beat.
    BD(3) | OH(3), BD(2), BD(3), 0, BD(1) | OH(1), 0, BD(3), BD(2),
    BD(3) | OH(3), 0, BD(3), 0, BD(1) | OH(1), BD(2), BD(3), 0,
    BD(3) | SD(3) | OH(3), 0, BD(3), BD(2), BD(1) | OH(1), 0, BD(3), 0,
    BD(3) | OH(3), BD(2), BD(3), 0, BD(1) | OH(1), 0, BD(3), BD(2),
    BD(3) | OH(3), 0, BD(3), 0, BD(1) | OH(1), BD(2), BD(3), 0,
    BD(3) | OH(3), 0, BD(3), BD(2), BD(1) | OH(1), 0, BD(3), 0,
    BD(3) | SD(3) | OH(3), BD(2), BD(3), 0, BD(1) | OH(1), 0, BD(3), BD(2),
    BD(3) | OH(3), 0, BD(3), 0, BD(1) | OH(1), BD(2), BD(3), 0,
    BD(3) | OH(3), 0, BD(3), BD(2), BD(1) | OH(1), 0, BD(3), 0,
    BD(3) | OH(3), BD(2), BD(3), 0, BD(1) | OH(1), 0, BD(3), BD(2),
    BD(3) | SD(3) | OH(3), 0, BD(3), 0, BD(1) | OH(1), BD(2), BD(3), 0,
    BD(3) | OH(3), 0, BD(3), BD(2), BD(1) | OH(1), 0, BD(3), 0,
    BD(3) | OH(3), BD(2), BD(3), 0, BD(1) | OH(1), 0, BD(3), BD(2),
    BD(3) | OH(3), 0, BD(3), 0, BD(1) | OH(1), BD(2), BD(3), 0,
    BD(3) | SD(3) | OH(3), 0, BD(3), BD(2), BD(1) | OH(1), 0, BD(3), 0,
    BD(3) | OH(3), BD(2), BD(3), 0, BD(1) | OH(1), 0, BD(3), BD(2),
    // Shuffle
    BD(3) | CH(3), 0, CH(1), 0,
    SD(3) | CH(2), 0, CH(1), 0,
    BD(2) | CH(3), 0, CH(1), SD(1),
    SD(3) | CH(2), 0, BD(1) | CH(1), 0,
    // Blues
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, BD(1) | PC(1) | CH(1), 0,
    BD(2) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, PC(1) | CH(1), SD(1),
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, CH(1), 0,
    BD(2) | CH(2), 0, CH(1), SD(1),
    SD(3) | CH(2), HT(1), BD(2) | OH(2), LT(2),
    // Swing
    // Ride on quarters and the last triplet of beats 2 and 4. Foot closes on 2 and 4.
    BD(1) | CY(2), 0, 0, 0,
    CH(2) | CY(3), 0, CY(1), 0,
    BD(1) | CY(2), SD(1), 0, 0,
    CH(2) | CY(3), 0, CY(1), 0,
    BD(1) | CY(2), 0, SD(1), 0,
    CH(2) | CY(3), 0, CY(1), 0,
    BD(1) | CY(2), 0, 0, 0,
    CH(2) | CY(3), 0, SD(1) | CY(1), 0,
    // Funk
    BD(3) | CH(2), 0, PC(1) | CH(1), BD(1) | CH(1),
    SD(3) | CH(2), 0, BD(2) | CH(1), SD(1) | OH(1),
    BD(2) | CH(2), SD(1), PC(2) | CH(1), BD(2) | CH(1),
    SD(3) | CH(2), 0, CH(1), PC(1),
    // Break
    BD(3) | CH(2), 0, CH(1), CH(1),
    SD(3) | CH(2), 0, BD(2) | CH(2), 0,
    OH(2), 0, SD(3) | CH(1), BD(2) | CH(1),
    BD(2) | CH(2), 0, CH(1), SD(1),
    BD(3) | CH(2), 0, CH(1), BD(2) | PC(1) | CH(1),
    SD(3) | CH(2), 0, SD(1) | CH(2), 0,
    BD(2) | CH(2), 0, CH(1), SD(3),
    LT(2), 0, BD(2) | SD(1) | OH(2), CH(1),
    // DnB
    BD(3) | CH(2), 0, CH(1), CH(1),
    SD(3) | CH(3), 0, CH(2), SD(1),
    CH(2), BD(3), CH(1), 0,
    SD(3) | CH(3), 0, OH(2), SD(1),
    BD(3) | CH(3), 0, CH(1), BD(2),
    SD(3) | CH(2), CH(1), SD(1) | CH(2), 0,
    CH(2), 0, BD(3) | OH(2), CH(1),
    SD(3) | CH(3), 0, CH(1), SD(1),
    // Hip-Hop
    BD(3) | CH(2), 0, 0, CH(1),
    SD(3), 0, CH(1), BD(2),
    CH(2), 0, BD(2) | CH(1), 0,
    SD(3), 0, CH(1), CH(1),
    // Disco
    BD(3) | CH(1), 0, OH(2), 0,
    BD(2) | SD(3) | CH(1), 0, OH(2), 0,
    BD(2) | CH(1), 0, OH(2), 0,
    BD(2) | SD(3) | CH(1), 0, OH(2), 0,
    // Electro
    // Supplied score, p. 1, two bars of 4/4. Quiet closed hat on the upper staff line.
    BD(3) | CH(1), 0, CH(1), CH(1),
    SD(3) | CH(1), CH(1), BD(3) | CH(1), CH(1),
    CH(1), CH(1), CH(1), CH(1),
    SD(3) | CH(1), 0, CH(1), CH(1),
    BD(3) | CH(1), 0, CH(1), CH(1),
    SD(3) | CH(1), CH(1), BD(3) | CH(1), CH(1),
    CH(1), CH(1), BD(3) | CH(1), CH(1),
    SD(3) | CH(1), BD(3) | CH(1), CH(1), CH(1),
    // Motorik
    BD(3) | CH(2), CH(1), CH(2), CH(1),
    BD(2) | SD(3) | CH(2), CH(1), CH(2), CH(1),
    BD(2) | CH(2), CH(1), CH(2), CH(1),
    BD(2) | SD(3) | CH(2), CH(1), CH(2), CH(1),
    // Reggae
    CH(2), 0, CH(1), 0,
    CH(2), 0, PC(1) | CH(1), 0,
    BD(3) | SD(2) | CH(2), 0, CH(1), 0,
    CH(2), 0, PC(2) | CH(1), 0,
    // Dub
    CH(1), 0, 0, 0,
    CH(1), 0, PC(1) | OH(1), 0,
    BD(3) | SD(2) | CH(1), 0, 0, 0,
    0, 0, BD(2) | PC(2), 0,
    BD(2) | CH(1), 0, 0, 0,
    CH(1), 0, PC(1), 0,
    BD(3) | SD(2), 0, OH(1), 0,
    0, 0, LT(2), 0,
    // Bossa
    BD(3) | PC(2) | CH(1), 0, CH(2), 0,
    CH(1), 0, BD(2) | PC(2) | CH(2), 0,
    BD(3) | CH(1), 0, CH(2), 0,
    PC(2) | CH(1), 0, BD(2) | CH(2), 0,
    BD(3) | CH(1), 0, CH(2), 0,
    PC(2) | CH(1), 0, BD(2) | CH(2), 0,
    BD(3) | CH(1), 0, PC(2) | CH(2), 0,
    CH(1), 0, BD(2) | CH(2), 0,
    // Samba
    BD(3) | CH(1), CH(1), PC(2) | CH(2), BD(1) | CH(1),
    BD(2) | LT(1) | CH(1), PC(1) | CH(1), CH(2), BD(1) | SD(2) | CH(1),
    BD(3) | CH(1), CH(1), PC(2) | CH(2), BD(1) | HT(1) | CH(1),
    BD(2) | LT(2) | CH(1), PC(1) | CH(1), CH(2), BD(1) | SD(2) | CH(1),
    // Waltz
    BD(3) | CH(1), 0, CH(1), 0,
    SD(2) | CH(2), 0, CH(1), 0,
    SD(2) | CH(2), 0, CH(1), 0,
    // Blues6/8
    BD(3) | CH(2), 0, CH(1), 0,
    CH(1), 0,
    SD(3) | CH(2), 0, CH(1), 0,
    BD(1) | CH(1), 0,
    BD(3) | CH(2), 0, CH(1), 0,
    BD(1) | CH(1), 0,
    SD(3) | CH(2), 0, HT(1) | CH(1), 0,
    LT(2) | OH(1), 0,
    // Folk 6/8
    BD(3) | CH(2), 0, PC(2), 0,
    SD(1) | CH(1), 0,
    BD(2) | CH(2), 0, SD(1) | CH(1), 0,
    PC(2), 0,
    // Odd 5/4
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, BD(2) | CH(1), 0,
    SD(2) | CH(2), 0, PC(1) | CH(1), 0,
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, BD(2) | CH(1), 0,
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, BD(2) | CH(1), 0,
    SD(2) | CH(2), 0, CH(1), 0,
    BD(3) | CH(2), 0, CH(1), 0,
    SD(3) | CH(2), 0, HT(1) | OH(2), LT(2),
    // Odd 7/8
    BD(3) | CH(2), 0, CH(1), 0,
    BD(2) | SD(3) | CH(2), 0, PC(1) | CH(1), 0,
    BD(3) | CH(2), 0, PC(1) | CH(1), 0,
    SD(2) | CH(1), 0,
},
#undef BD
#undef SD
#undef PC
#undef LT
#undef HT
#undef CH
#undef OH
#undef CY

.factory_patterns = {
    {0, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Straight
    {16, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // Rock
    {48, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // HardRock
    {80, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // Punk
    {112, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // HalfTime
    {144, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // Stoner
    {176, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // D-Beat
    {208, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // Thrash
    {240, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // DoubleBD
    {272, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Blast
    {288, {4, 4, 4, THIRTY_SECOND, 32, {8, 8, 8, 8}}}, // Bleep
    {416, {4, 4, 1, 1, 16, {4, 4, 4, 4}}}, // Shuffle
    {432, {4, 4, 2, 1, 16, {4, 4, 4, 4}}}, // Blues
    {464, {4, 4, 2, 1, 16, {4, 4, 4, 4}}}, // Swing
    {496, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Funk
    {512, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // Break
    {544, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // DnB
    {576, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Hip-Hop
    {592, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Disco
    {608, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // Electro
    {640, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Motorik
    {656, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Reggae
    {672, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // Dub
    {704, {4, 4, 2, 0, 16, {4, 4, 4, 4}}}, // Bossa
    {736, {4, 4, 1, 0, 16, {4, 4, 4, 4}}}, // Samba
    {752, {3, 4, 1, 0, 12, {4, 4, 4}}}, // Waltz
    {764, {6, 8, 2, 0, 12, {6, 6}}}, // Blues6/8
    {788, {6, 8, 1, 0, 12, {6, 6}}}, // Folk 6/8
    {800, {5, 4, 2, 0, 20, {12, 8}}}, // Odd 5/4
    {840, {7, 8, 1, 0, 14, {4, 4, 6}}}, // Odd 7/8
},
