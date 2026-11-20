/* image_layout.h — Layout estático real do executável main.elf de Bayonetta Origins */
#ifndef IMAGE_LAYOUT_H
#define IMAGE_LAYOUT_H

#define FILE_IMAGE             0x1d66810ULL
#define IMAGE_SIZE             0x50f6000ULL
#define GUEST_RO_END           0x1bd8000ULL
#define RELA                   0x1584060ULL
#define RELASZ                 4390056ULL
#define JMPREL                 0x19b3d08ULL
#define PLTRELSZ               6720ULL
#define MAIN_SYMTAB            0x19b61a8ULL
#define MAIN_STRTAB            0x19b7f18ULL
#define INIT_ARRAY_OFF         0x1d66390ULL
#define INIT_ARRAY_SIZE        1152ULL
#define DT_INIT_OFF            0x30ULL
#define SDK_IMAGE_SPAN         0xda7000ULL
#define NNINIT_STARTUP_OFF     0x153a700ULL
#define NN_MAIN_OFF            0xff8710ULL
#define GAME_ALIGNED_ALLOC_OFF 0x580ULL
#define GAME_FREE_OFF          0x490ULL
#define GAME_OPDELETE_OFF      0x1538ae0ULL

#endif
