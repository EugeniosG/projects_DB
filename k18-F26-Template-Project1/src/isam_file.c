#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bf.h"
#include "block_records.h"
#include "isam_file.h"
#include "record.h"

#if ISAM_BUFFERS_FOR_SORTING < 3
#error "ISAM buffer for shorting must be >=3"
#endif
#define INT_SZ sizeof(int)

/* Βοηθητικό macro: καλεί μια συνάρτηση του επιπέδου BF και, σε περίπτωση
   σφάλματος, εκτυπώνει την περιγραφή του και επιστρέφει HP_ERROR */
#define CALL_BF(call)         \
  {                           \
    BF_ErrorCode code = call; \
    if (code != BF_OK) {      \
      BF_PrintError(code);    \
      Error_Code = ISAM_ERROR;  \
      return ISAM_ERROR;        \
    }                         \
  }

/* κατάσταση ανά ανοιχτό αρχείο, με δείκτη το fd (χωρίς malloc) */
static BF_Block *meta_block[BF_MAX_OPEN_FILES]; // pinned block 0
static ISAM_info *meta_info[BF_MAX_OPEN_FILES]; // ISAM_info μέσα στο block 0
static char open_name[BF_MAX_OPEN_FILES][256]; // όνομα κάθε ανοιχτού isam
static int it_active[BF_MAX_OPEN_FILES]; // 1 αν τρέχει αναζήτηση
static int it_op[BF_MAX_OPEN_FILES]; // operation της αναζήτησης που τρέχει
static char it_value[BF_MAX_OPEN_FILES][25]; // value της αναζήτησης που τρέχει
static int it_last_bid[BF_MAX_OPEN_FILES]; // τελευταίο blockID που επιστράφηκε
int Error_Code = ISAM_OK; // κωδικός του τελευταίου σφάλματος

//βοηθητικη συναρτηση που κανονικοποιει το κλειδι σε σταθερο μηκος, ωστε οι συγκρισεις να ειναι σωστες
static void make_key(const ISAM_info *info, char *dst, const void *src) {
  if (info->attrlen == INT_SZ)
    memcpy(dst, src, INT_SZ);
  else {
    memset(dst, 0, info->attrlen);
    strncpy(dst, (const char *)src, info->attrlen);
  }
}

//διαβάζει πόσα entries έχει το block (πρώτα 4 bytes)
static int get_count(char *data){
  int c;
  memcpy(&c, data, INT_SZ);
  return c;
}
//γράφει πόσα entries έχει το block (πρώτα 4 bytes)
static void set_count(char *data, int c){
  memcpy(data, &c, INT_SZ);
}

/* συγκρίνει δύο κλειδιά και επιστρέφει <0, 0, >0 όπως η strcmp */
static int compare_keys(void *a, void *b, int attrlen){
    if (attrlen == INT_SZ){ // id ή postcode
        int x = *(int *)a;
        int y = *(int *)b;
        if (x < y) return -1;
        if (x > y) return 1;
        return 0;
    }
    return strncmp((char *)a, (char *)b, attrlen); // firstname, lastname, city
}

ISAM_ErrorCode ISAM_CreateIndex(const char *fileName, const char *attrName, const int attrLen){
    if(fileName == NULL || attrName == NULL || attrLen <= 0 || attrLen > 25){
        Error_Code = ISAM_ERROR;
        return ISAM_ERROR;
    }

    char indexname[256];
    
    int fd;
    BF_Block *block;

    sprintf(indexname, "%s-%s.isam", fileName, attrName); // π.χ. customers-id.isam
    CALL_BF(BF_CreateFile(indexname));
    CALL_BF(BF_OpenFile(indexname, &fd));
    BF_Block_Init(&block);
    CALL_BF(BF_AllocateBlock(fd, block));

    char *data = BF_Block_GetData(block);
    memset(data, 0, BF_BLOCK_SIZE);

    ISAM_info *info = (ISAM_info *) data;     // το ISAM_info στην αρχή του block 0
    // Αρχικοποιώ όλα τα πεδία του ISAM_info
    memcpy(info->type, "ISAM", strlen("ISAM") + 1);
    info->attrlen = attrLen;
    info->entriesPerBlock = ((BF_BLOCK_SIZE - INT_SZ) / (attrLen + INT_SZ)); // 4 bytes header για το count
    info->NumBlocks = 0;
    info->LastBlock = 0;
    info->isSorted = 0; 
    info->entries_in_last_block = 0;
    info->iter_block = 1;
    info->iter_slot = 0;

    BF_Block_SetDirty(block);
    CALL_BF(BF_UnpinBlock(block));
    BF_Block_Destroy(&block);
    CALL_BF(BF_CloseFile(fd));
    return ISAM_OK;
} 

ISAM_ErrorCode ISAM_DestroyIndex(const char *IndexFileName){
    if(IndexFileName == NULL){
        Error_Code = ISAM_ERROR;
        return ISAM_ERROR;
    }
    for(int i = 0; i < BF_MAX_OPEN_FILES; i++){ // δεν σβήνεται αν είναι ανοιχτό
        if(meta_block[i] != NULL && strcmp(open_name[i], IndexFileName) == 0){
            Error_Code = ISAM_ERROR;
            return ISAM_ERROR;
        }
    }
    if(remove(IndexFileName) != 0){
        Error_Code = ISAM_ERROR;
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
    Error_Code = ISAM_ERROR;
    return ISAM_ERROR;
    }
    BF_Block_Init(&block);

    if(BF_GetBlock(fd, 0, block) != BF_OK){
    BF_Block_Destroy(&block);
    CALL_BF(BF_CloseFile(fd));
    Error_Code = ISAM_ERROR;
    return ISAM_ERROR;
    }

    ISAM_info *info = (ISAM_info *) BF_Block_GetData(block);
    // ελέγχω αν είναι ISAM αρχείο
    if(memcmp(info->type, "ISAM", strlen("ISAM") + 1) != 0){
    BF_UnpinBlock(block);
    BF_Block_Destroy(&block);
    CALL_BF(BF_CloseFile(fd));
    Error_Code = ISAM_ERROR;
    return ISAM_ERROR;
  }

  info->iter_block = 1; //iterator από την αρχή (1, 0)
  info->iter_slot = 0;
  strncpy(open_name[fd], IndexFileName, 255); // όνομα για τον έλεγχο της DestroyIndex 255 + \0
  meta_block[fd] = block;
  meta_info[fd] = info;
  it_active[fd] = 0;
  *IndexFileDesc = fd;
  return ISAM_OK;
}

ISAM_ErrorCode ISAM_CloseIndexFile(int IndexFileDesc){
    int fd = IndexFileDesc;
    if(!(fd >= 0 && fd < BF_MAX_OPEN_FILES && meta_block[fd] != NULL)){
        Error_Code = ISAM_ERROR;
        return ISAM_ERROR;
    }

    BF_Block_SetDirty(meta_block[IndexFileDesc]);
    CALL_BF(BF_UnpinBlock(meta_block[IndexFileDesc]));
    BF_Block_Destroy(&meta_block[IndexFileDesc]);
    meta_block[IndexFileDesc] = NULL;
    meta_info[IndexFileDesc] = NULL;
    open_name[IndexFileDesc][0] = '\0';
    it_active[IndexFileDesc] = 0;

    CALL_BF(BF_CloseFile(IndexFileDesc));
    return ISAM_OK;
}

ISAM_ErrorCode ISAM_InsertEntry(int IndexFileDesc, void *entryValue, void *entryBlockID){
    int fd = IndexFileDesc;
    if(!(fd >= 0 && fd < BF_MAX_OPEN_FILES && meta_block[fd] != NULL)){
        Error_Code = ISAM_ERROR;
        return ISAM_ERROR;
    }

    ISAM_info *info = meta_info[IndexFileDesc];
    if(info->isSorted){
        Error_Code = ISAM_ERROR;
        return ISAM_ERROR;
    }

    BF_Block *block;
    BF_Block_Init(&block);
    int needNew = 1;

    if(info->LastBlock != 0){
        CALL_BF(BF_GetBlock(IndexFileDesc, info->LastBlock, block));
        if(get_count(BF_Block_GetData(block)) < info->entriesPerBlock){
            needNew = 0;
        }
        else{
            CALL_BF(BF_UnpinBlock(block));
        }
    }
    if(needNew){
        int n;
        CALL_BF(BF_AllocateBlock(IndexFileDesc, block));
        CALL_BF(BF_GetBlockCounter(IndexFileDesc, &n));

        memset(BF_Block_GetData(block), 0, BF_BLOCK_SIZE);
        info->LastBlock = n - 1;
        info->NumBlocks++;
    }

    char *data = BF_Block_GetData(block);
    int c; 
    memcpy(&c, data, INT_SZ); 
    int count = c;
    char *e = data + INT_SZ + count * (info->attrlen + INT_SZ);
    make_key(info, e, entryValue);
    memcpy(e + info->attrlen, entryBlockID, INT_SZ);
    set_count(data, count + 1);

    BF_Block_SetDirty(block);
    BF_Block_SetDirty(meta_block[IndexFileDesc]);
    CALL_BF(BF_UnpinBlock(block));
    BF_Block_Destroy(&block);
    return ISAM_OK;
}

ISAM_ErrorCode ISAM_SortAscending(int IndexFileDesc){
    return 1;
}

ISAM_ErrorCode ISAM_GetNextEntry(int IndexFileDesc, void *value, int operation, int *retBlockID){
    int fd = IndexFileDesc;
    if(!(fd >= 0 && fd < BF_MAX_OPEN_FILES && meta_block[fd] != NULL)){
        Error_Code = ISAM_ERROR;
        return ISAM_ERROR;
    }
    if(value == NULL || retBlockID == NULL || operation < 1 || operation > 3){ // operation 1, 2, 3
        Error_Code = ISAM_ERROR;
        return ISAM_ERROR;
    }

    ISAM_info *info = meta_info[fd];
    char key[25]; // το value σε σταθερό μήκος, σαν το index
    make_key(info, key, value);
      // αναζήτηση αν δεν τρέχει καμία ή άλλαξε value ή operation
    if(it_active[fd] == 0 || it_op[fd] != operation || compare_keys(it_value[fd], key, info->attrlen) != 0){
        info->iter_block = 1; //iterator από την αρχή (1, 0)
        info->iter_slot = 0;
        it_op[fd] = operation;
        memcpy(it_value[fd], key, info->attrlen);
        it_last_bid[fd] = -1; // κανένα block
        it_active[fd] = 1;
    }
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
}