#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bf.h"
#include "block_records.h"
#include "isam_file.h"
#include "record.h"

#if ISAM_BUFFER_FOR_SORTING < 3
#error "ISAM buffer for shorting must be >=3"
#endif

/* Βοηθητικό macro: καλεί μια συνάρτηση του επιπέδου BF και, σε περίπτωση
   σφάλματος, εκτυπώνει την περιγραφή του και επιστρέφει HP_ERROR */
#define CALL_BF(call)         \
  {                           \
    BF_ErrorCode code = call; \
    if (code != BF_OK) {      \
      BF_PrintError(code);    \
      return ISAM_ERROR;        \
    }                         \
  }

/* κατάσταση ανά ανοιχτό αρχείο, με δείκτη το fd (χωρίς malloc) */
static BF_Block *meta_block[BF_MAX_OPEN_FILES] // pinned block 0
static ISAM_info *meta_info[BF_MAX_OPEN_FILES] // ISAM_info μέσα στο block 0

ISAM_ErrorCode ISAM_CreateIndex(const char *fileName, const char *attrName, const int attrLen){
    if(fileName == NULL || attrName == NULL || attrLen <= 0 || attrLen > 25){
        return ISAM_ERROR;
    }

    char indexname[256];
    
    int fd;
    BF_Block *block;

    CALL_BF(BF_CreateFile(fileName));
    CALL_BF(BF_OpenFile(fileName, &fd));
    BF_Block_Init(&block);
    CALL_BF(BF_AllocateBlock(fd, block));

    char *data = BF_Block_GetData(block);
    memset(data, 0, BF_BLOCK_SIZE);

    ISAM_info *info = (ISAM_info *) data;     // το ISAM_info στην αρχή του block 0
    // Αρχικοποιώ όλα τα πεδία του ISAM_info
    memcpy(info->type, "ISAM", strlen("ISAM") + 1);
    info->attrlen = attrLen;
    info->entriesPerBlock = (BF_BLOCK_SIZE / (attrLen + sizeof(int)));
    info->NumBlocks = 0;
    info->LastBlock = 0;
    info->isSorted = 0; 

    BF_Block_SetDirty(block);
    CALL_BF(BF_UnpinBlock(block));
    BF_Block_Destroy(&block);
    CALL_BF(BF_CloseFile(fd));
    return ISAM_OK;
} 

ISAM_ErrorCode ISAM_DestroyIndex(const char *IndexFileName){
    if(IndexFileName == NULL){
        return ISAM_ERROR;
    }
    if(remove(IndexFileName) != 0){
        return ISAM_ERROR;
    }
    return ISAM_OK;
}

ISAM_ErrorCode ISAM_OpenIndexFile(const char *IndexFileName, int *IndexFileDesc){
    int fd;
    BF_Block *block;

    CALL_BF(BF_OpenFile(IndexFileName, &fd));
    if(fd < 0 || fd >= BF_MAX_OPEN_FILES){
    BF_CloseFile(fd);
    return ISAM_ERROR;
    }
    BF_Block__init(&block);

    if(BF_GetBlock(fd, 0, block) != BF_OK){
    BF_Block_Destroy(&block);
    CALL_BF(BF_CloseFile(fd));
    return ISAM_ERROR;
    }

    ISAM_info *info = (ISAM_info *) BF_Block_GetData(block);
    // ελέγχω αν είναι ISAM αρχείο
    if(memcmp(info->type, "ISAM", strlen("ISAM") + 1) != 0){
    BF_UnpinBlock(block);
    BF_Block_Destroy(&block);
    CALL_BF(BF_CloseFile(fd));
    return ISAM_ERROR;
  }

  info->iter_block = 1; //iterator από την αρχή (1, 0)
  info->iter_slot = 0;

  meta_block[fd] = block;
  meta_info[fd] = info;
  it_active[fd] = 0;
  *IndexFileDesc = fd;
  return ISAM_OK
}

ISAM_ErrorCode ISAM_CloseIndexFile(const char *IndexFileName, const char *IndexFileDesc){
    if(!(fd >= 0 && fd < BF_MAX_OPEN_FILES && meta_block[fd] != NULL)){
        return ISAM_ERROR;
    }

    BF_Block_SetDirty(meta_block[IndexFileDesc]);
    CALL_BF(BF_UnpinBlock(meta_block[IndexFileDesc]));
    BF_Block_Destroy(&meta_block[IndexFileDesc]);
    meta_block[IndexFileDesc] = NULL;
    meta_info[IndexFileDesc] = NULL;
    open_name[IndexFileDesc][0] = '\0';
    it_actve[IndexFileDesc] = 0;

    CALL_BF(BF_CloseFile(IndexFileDesc));
    return ISAM_OK;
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
    const char *msg;
    switch (Error_Code){
        case ISAM_OK :
            msg = "no error"; 
            break;
        case ISAM_ERROR:
            msg = "error";
            break;
        case ISAM_EOVAL:
            msg = "no more matching entries";
            break;
        case ISAM_EOF:
            msg = "end of file";
            break;
        default:
            msg = "unknown error";
            break;
    }
    fprintf(stderr, "%s: %s\n", ErrorString, msg);
}

void ISAM_Close(){
    for (int i=0 ; i<BF_MAX_OPEN_FILES ; i++){
        if(meta_block[i]!= NULL){
            ISAM_CloseIndexFile(i);
        }
    } 
    return ISAM_OK;
}