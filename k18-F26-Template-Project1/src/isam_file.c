#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bf.h"
#include "block_records.h"
#include "isam_file.h"
#include "records.h"

/* Βοηθητικό macro: καλεί μια συνάρτηση του επιπέδου BF και, σε περίπτωση
   σφάλματος, εκτυπώνει την περιγραφή του και επιστρέφει HP_ERROR */
#define CALL_BF(call)         \
  {                           \
    BF_ErrorCode code = call; \
    if (code != BF_OK) {      \
      BF_PrintError(code);    \
      return HP_ERROR;        \
    }                         \
  }

ISAM_ErrorCode ISAM_CreateIndex(const char *fileName, const char *attrName, const int attrlen){
    return 1;
}

ISAM_ErrorCode ISAM_DestroyIndex(const char *IndexFileName){
    return 1;
}

ISAM_ErrorCode ISAM_OpenIndexFile(const char *IndexFileName){
    return 1;
}

ISAM_ErrorCode ISAM_CloseIndexFile(const char *IndexFileName, const char *IndexFileDesc){
    return 1;
}

ISAM_ErrorCode ISAM_InsertEntry(int IndexFileDesc, void *entryValue, void *entryBlockID){
    return 1;
}

ISAM_ErrorCode ISAM_SortAscending(int IndexFileDesc){
    return 1;
}

ISAM_ErrorCode ISAM_GeetNextEntry(int IndexFileDesc, void *value, int operation, int *retBlockID){
    return 1;
}

void ISAM_PrintError(char *ErrorString){
    return 1;
}

void ISAM_Close(){
    return 1;
}