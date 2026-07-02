#pragma once
// libctru (act.h) y el protobuf de cspot (authentication.pb.h) definen ambos
// "AccountInfo". Renombramos el de libctru en nuestras TUs: no usamos ACT.
#define AccountInfo Ctru_AccountInfo
#include <3ds.h>
#undef AccountInfo
