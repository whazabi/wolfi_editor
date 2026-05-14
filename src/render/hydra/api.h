#pragma once 

#include "pxr/base/arch/export.h"

#if defined(PXR_STATIC)
#   define WOLFIHYDRA_API
#   define WOLFIHYDRA_API_TEMPLATE_CLASS(...)
#   define WOLFIHYDRA_API_TEMPLATE_STRUCT(...)
#   define WOLFIHYDRA_LOCAL
#else
#   if defined(WOLFIHYDRA_EXPORTS)
#       define WOLFIHYDRA_API ARCH_EXPORT
#       define WOLFIHYDRA_API_TEMPLATE_CLASS(...) ARCH_EXPORT_TEMPLATE(class, __VA_ARGS__)
#       define WOLFIHYDRA_API_TEMPLATE_STRUCT(...) ARCH_EXPORT_TEMPLATE(struct, __VA_ARGS__)
#   else
#       define WOLFIHYDRA_API ARCH_IMPORT
#       define WOLFIHYDRA_API_TEMPLATE_CLASS(...) ARCH_IMPORT_TEMPLATE(class, __VA_ARGS__)
#       define WOLFIHYDRA_API_TEMPLATE_STRUCT(...) ARCH_IMPORT_TEMPLATE(struct, __VA_ARGS__)
#   endif
#   define WOLFIHYDRA_LOCAL ARCH_HIDDEN
#endif
