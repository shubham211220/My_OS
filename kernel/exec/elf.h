#ifndef ELF_H
#define ELF_H
#include "../kernel.h"

/*
 * Load an ELF32 executable from the VFS into a fresh address space.
 *
 * path:         VFS path (e.g., "/bin/hello")
 * page_dir_out: receives the new process's page directory pointer
 * entry_out:    receives the ELF entry point virtual address
 *
 * Returns true on success.
 * On failure, any allocated resources are cleaned up internally.
 */
bool elf_load(const char* path, uint32_t** page_dir_out, uint32_t* entry_out);

#endif
