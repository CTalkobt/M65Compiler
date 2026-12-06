#include "FarPointer.hpp"
#include "FixedType.hpp"
#include "TypeInfo.hpp"
#include "TypeSystem.hpp"
#include <stdexcept>

int TypeInfo::getTypeSize(const std::string& type, int ptrLevel, int arraySize,
                          const std::map<std::string, std::shared_ptr<TypeInfo::StructInfo>>& structs) {
    int size = 0;
    if (ptrLevel > 0) size = 2;
    else if (type == "char") size = 1;
    else if (type == "_Bool" || type == "__bit") size = 1;
    else if (type == "int") size = 2;
    else if (int fb = fixedTypeBits(type)) size = fb / 8;
    else if (int bd = bcdTypeDigits(type)) size = bd / 2;
    else if (isFarPointerType(type)) size = 4;
    else if (isNearPointerType(type)) size = 1;
    else if (type == "short") size = 2;
    else if (type == "long") size = 4;
    else if (type == "float" || type == "double" || type == "long double") size = 5;  // CBM 40-bit
    else if (type.length() >= 5 && type.substr(0, 5) == "enum ") size = TypeSystem::enumInfo(type).size;
    else if (type.substr(0, 7) == "struct " || type.substr(0, 6) == "union ") {
        std::string sName = type.substr(type.find(' ') + 1);
        if (structs.count(sName)) size = structs.at(sName)->totalSize;
        else throw std::runtime_error("Unknown struct/union type: " + sName);
    }
    if (arraySize >= 0) size *= arraySize;
    return size;
}
