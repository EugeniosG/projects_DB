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
#define INT_SZ ((int)sizeof(int))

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
int ISAM_IOs = 0; // blocks του .isam που διάβασε η αναζήτηση

//βοηθητικη συναρτηση που κανονικοποιει το κλειδι σε σταθερο μηκος, ωστε οι συγκρισεις να ειναι σωστες
static void make_key(const ISAM_info *info, char *dst, const void *src) {
  if (info->attrlen == INT_SZ)
    memcpy(dst, src, INT_SZ);
  else {
    memset(dst, 0, info->attrlen);
    strncpy(dst, (const char *)src, info->attrlen);
  }
}

//βοηθητικη συναρτησ που χρησημοποιουν οι vent, merge_pass και build_level2
static char *entry_at(char *data, const ISAM_info *info, int i){
    return data + INT_SZ + i * (info->attrlen + INT_SZ);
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

//------------βπηθιτικες συναρτησεις για την υλοποιηση της ISAM_SortAscending---------------------

//η συναρτηση επιστρεφει τον δεικτη στο i-οστο entry
static char *vent(const ISAM_info *info, char **dp, int i){
    return entry_at(dp[i / info->entriesPerBlock], info, i % info->entriesPerBlock);
}

//ανταλλασει δυο entries μεταξυ τους χρησημοποιωντας ενα προσωρινο buffer
static void swap_entries(const ISAM_info *info, char *a, char *b){
    char t[64];
    int sz = info->attrlen + INT_SZ;
    memcpy(t, a, sz);
    memcpy(a, b, sz);
    memcpy(b, t, sz);
}

// η συναρτηση αυτη βαζει το root στην σωστη θεση συγκρινοντας το root με τα παιδια του
static void sift_down(const ISAM_info *info, char **dp, int root, int n){  
    while(1){
        int child = 2*root + 1;
        if(child >= n){
            break;
        }
        if(child + 1 < n && compare_keys(vent(info, dp, child), vent(info, dp, child + 1), info->attrlen) < 0){
            child++;
        }
        if(compare_keys(vent(info, dp, root), vent(info, dp, child), info->attrlen) < 0){
            swap_entries(info, vent(info, dp, root), vent(info, dp, child));
            root = child;
        }
        else{
            break;
        }
    }   
}

//ταξινομει n entries μεσα στα pinned blocks (heap sort, χωρις βοηθητικο πινακα)
static void heap_sort(const ISAM_info *info, char **dp, int n){
    for(int i = n/2 - 1 ; i >= 0 ; i--){ // φτιάχνει το heap
        sift_down(info, dp, i, n);
    }
    for(int end = n - 1 ; end > 0 ; end--){
        swap_entries(info, vent(info, dp, 0), vent(info, dp, end)); // το μεγαλύτερο στο τέλος κάθε φορά
        sift_down(info, dp, 0, end);
    }
}

//pass 0 του external sort: ταξινομει καθε ομαδα απο M blocks και τη γραφει στη θεση της (run)
static ISAM_ErrorCode form_runs(const ISAM_info *info, int fd){
    const int M = ISAM_BUFFERS_FOR_SORTING;
    const int N = info->NumBlocks;
    BF_Block *sb[ISAM_BUFFERS_FOR_SORTING]; //πινακας απο δεικτες σε δομες BF_Block
    char *dp[ISAM_BUFFERS_FOR_SORTING];     //πινακας απο δεικτες στα δεδομενα των pinned blocks

    for(int i = 0 ; i < M ; i++){
        BF_Block_Init(&sb[i]);
    }

    for(int start = 1 ; start <= N ; start += M){ // ένα run κάθε M blocks
        int nb = (N - start + 1 < M) ? (N - start + 1) : M; // το τελευταίο run μπορεί να είναι μικρότερο
        int total = 0; // πόσα entries έχει το run
        for(int j = 0 ; j < nb ; j++){ // pin όλα τα blocks του run
            CALL_BF(BF_GetBlock(fd, start + j, sb[j]));
            dp[j] = BF_Block_GetData(sb[j]);
            total += get_count(dp[j]);
        }
        heap_sort(info, dp, total); // ταξινόμηση μέσα στα pinned blocks
        for(int j = 0 ; j < nb ; j++){ // πίσω στη θέση τους
            BF_Block_SetDirty(sb[j]);
            CALL_BF(BF_UnpinBlock(sb[j]));
        }
    }
    for(int i = 0 ; i < M ; i++){
        BF_Block_Destroy(&sb[i]);
    }
    return ISAM_OK;
}

//η συναρτηση αυτη συνγωνευει ομαδες απο ηδη ταξινομιμένα runs σε λιγοτερα αλλα μεγαλυτερα ταξινομιμενο runs
static ISAM_ErrorCode merge_pass(const ISAM_info *info, int srcfd, int dstfd, int N, int R){
    const int K = ISAM_BUFFERS_FOR_SORTING - 1; // K είσοδοι + 1 έξοδος = M pinned
    const int epb = info->entriesPerBlock;
    const int esz = info->attrlen + INT_SZ;

    BF_Block *inb[ISAM_BUFFERS_FOR_SORTING];
    char *dat[ISAM_BUFFERS_FOR_SORTING];
    int cur[ISAM_BUFFERS_FOR_SORTING], rend[ISAM_BUFFERS_FOR_SORTING];
    int pos[ISAM_BUFFERS_FOR_SORTING], cnt[ISAM_BUFFERS_FOR_SORTING];
    BF_Block *outb;

    for(int j = 0; j < K; j++)
        BF_Block_Init(&inb[j]);
    BF_Block_Init(&outb);

    for(int g = 1; g <= N; g += K * R){ // κάθε ομάδα K runs γίνεται ένα run
        int k = 0; // πόσα runs έχει η ομάδα
        for(int j = 0; j < K; j++){ // pin το πρώτο block κάθε run
            int rs = g + j * R;
            if(rs > N)
                break;
            int re = rs + R - 1;
            if(re > N)
                re = N;
            CALL_BF(BF_GetBlock(srcfd, rs, inb[j]));
            dat[j] = BF_Block_GetData(inb[j]);
            cnt[j] = get_count(dat[j]);
            pos[j] = 0;
            cur[j] = rs;
            rend[j] = re;
            k++;
        }

        int active = k, nextOut = g, outCnt = 0, outPinned = 0;
        char *outData = NULL;

        while(active > 0){ // όσο υπάρχουν runs με entries
            int best = -1; // το run με το μικρότερο τρέχον entry
            for(int j = 0; j < k; j++){
                if(cur[j] == -1)
                    continue;
                if(best == -1 ||
                   compare_keys(entry_at(dat[j], info, pos[j]), entry_at(dat[best], info, pos[best]), info->attrlen) < 0)
                    best = j;
            }

            if(!outPinned){ // νέο block εξόδου
                CALL_BF(BF_GetBlock(dstfd, nextOut, outb));
                outData = BF_Block_GetData(outb);
                outCnt = 0;
                outPinned = 1;
            }
            memcpy(entry_at(outData, info, outCnt), entry_at(dat[best], info, pos[best]), esz);
            outCnt++;
            if(outCnt == epb){ // γέμισε, γράφεται
                set_count(outData, outCnt);
                BF_Block_SetDirty(outb);
                CALL_BF(BF_UnpinBlock(outb));
                outPinned = 0;
                nextOut++;
            }

            pos[best]++;
            if(pos[best] == cnt[best]){ // τέλος block εισόδου
                CALL_BF(BF_UnpinBlock(inb[best]));
                cur[best]++;
                if(cur[best] > rend[best]){ // τέλος του run
                    cur[best] = -1;
                    active--;
                }
                else{ // επόμενο block του ίδιου run
                    CALL_BF(BF_GetBlock(srcfd, cur[best], inb[best]));
                    dat[best] = BF_Block_GetData(inb[best]);
                    cnt[best] = get_count(dat[best]);
                    pos[best] = 0;
                }
            }
        }
        if(outPinned){ // το τελευταίο block εξόδου, μπορεί να μην είναι γεμάτο
            set_count(outData, outCnt);
            BF_Block_SetDirty(outb);
            CALL_BF(BF_UnpinBlock(outb));
        }
    }

    for(int j = 0; j < K; j++)
        BF_Block_Destroy(&inb[j]);
    BF_Block_Destroy(&outb);
    return ISAM_OK;
}

//συναρτηση που αντιγραφει τα blocks 1...N απο srcfd στο dstfd
static ISAM_ErrorCode copy_blocks(int srcfd, int dstfd, int N){
    BF_Block *s, *d;
    BF_Block_Init(&s);
    BF_Block_Init(&d);
    for(int b = 1 ; b <= N ; b++){
        CALL_BF(BF_GetBlock(srcfd, b, s));
        CALL_BF(BF_GetBlock(dstfd, b, d));
        memcpy(BF_Block_GetData(d), BF_Block_GetData(s), BF_BLOCK_SIZE);
        BF_Block_SetDirty(d);
        CALL_BF(BF_UnpinBlock(s));
        CALL_BF(BF_UnpinBlock(d));
    }
    BF_Block_Destroy(&s);
    BF_Block_Destroy(&d);
    return ISAM_OK;
}

//2ο επιπεδο: στο τελος του .isam, ενα ζευγος <πρωτο κλειδι, blockID> για καθε block του 1ου επιπεδου
static ISAM_ErrorCode build_level2(const ISAM_info *info, int fd){
    const int N = info->NumBlocks;
    const int epb = info->entriesPerBlock;
    BF_Block *l1, *l2;
    char *l2data = NULL;
    int cnt = 0;

    BF_Block_Init(&l1);
    BF_Block_Init(&l2);
    for(int b = 1; b <= N; b++){
        if((b - 1) % epb == 0){ // γέμισε το block του 2ου επιπέδου, νέο στο τέλος
            if(b > 1){
                set_count(l2data, cnt);
                BF_Block_SetDirty(l2);
                CALL_BF(BF_UnpinBlock(l2));
            }
            CALL_BF(BF_AllocateBlock(fd, l2));
            l2data = BF_Block_GetData(l2);
            memset(l2data, 0, BF_BLOCK_SIZE);
            cnt = 0;
        }
        CALL_BF(BF_GetBlock(fd, b, l1));
        char *e = entry_at(l2data, info, cnt);
        memcpy(e, entry_at(BF_Block_GetData(l1), info, 0), info->attrlen); // το πρώτο κλειδί του block b
        memcpy(e + info->attrlen, &b, INT_SZ); // και το id του
        cnt++;
        CALL_BF(BF_UnpinBlock(l1));
    }
    if(N > 0){
        set_count(l2data, cnt);
        BF_Block_SetDirty(l2);
        CALL_BF(BF_UnpinBlock(l2));
    }
    BF_Block_Destroy(&l1);
    BF_Block_Destroy(&l2);
    return ISAM_OK;
}
//-------------------τελος των βοηθητικων συναρτησεων-------------------

//external sort του 1ου επιπεδου (runs + περασματα συγχωνευσης) και μετα δημιουργια του 2ου επιπεδου
ISAM_ErrorCode ISAM_SortAscending(int IndexFileDesc){
    int fd = IndexFileDesc;
    if(!(fd >= 0 && fd < BF_MAX_OPEN_FILES && meta_block[fd] != NULL)){
        return ISAM_ERROR;
    }

    ISAM_info *info = meta_info[fd];
    if(info->isSorted){ // ήδη ταξινομημένο, καμία αλλαγή
        return ISAM_OK;
    }

    const int M = ISAM_BUFFERS_FOR_SORTING;
    const int K = M - 1;
    const int N = info->NumBlocks;
    ISAM_ErrorCode r;

    if(N > 0){
        r = form_runs(info, fd); // pass 0
        if(r != ISAM_OK){
            return r;
        }

        if(N > M){ // πάνω από ένα run, χρειάζεται συγχώνευση
            char tmpName[300];
            int tfd;
            snprintf(tmpName, sizeof(tmpName), "%s.tmp", open_name[fd]); // προσωρινό αρχείο για τα runs
            remove(tmpName);
            CALL_BF(BF_CreateFile(tmpName));
            CALL_BF(BF_OpenFile(tmpName, &tfd));
            
            BF_Block *b;
            BF_Block_Init(&b);
            for(int i = 0 ; i <= N ; i++){ // N+1 άδεια blocks, ίδιες θέσεις με το .isam
                CALL_BF(BF_AllocateBlock(tfd, b));
                memset(BF_Block_GetData(b), 0, BF_BLOCK_SIZE);
                BF_Block_SetDirty(b);
                CALL_BF(BF_UnpinBlock(b));
            }
            BF_Block_Destroy(&b);

            int src = fd;
            int dst = tfd;
            for(int R = M ; R < N ; R *= K){ // κάθε πέρασμα: runs των R blocks γίνονται runs των R*K
                r = merge_pass(info, src, dst, N, R);
                if(r != ISAM_OK){
                    return r;
                }
                int t = src; // η έξοδος γίνεται είσοδος στο επόμενο πέρασμα
                src = dst;
                dst = t;
            }
            if(src != fd){ // το αποτέλεσμα έμεινε στο .tmp
                r = copy_blocks(src, fd, N);
                if(r != ISAM_OK){
                    return r;
                }
            }
            CALL_BF(BF_CloseFile(tfd));
            remove(tmpName);
        }
    }

    r = build_level2(info, fd); // 2ο επίπεδο
    if(r != ISAM_OK){
        return r;
    }
    info->isSorted = 1;
    it_active[fd] = 0;
    BF_Block_SetDirty(meta_block[fd]);
    return ISAM_OK;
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

        // ταξινομημένο: το 2ο επίπεδο δίνει το block εκκίνησης
        if(info->isSorted && operation != 2 && info->NumBlocks > 0){
            int first2 = info->NumBlocks + 1;
            int num2 = (info->NumBlocks + info->entriesPerBlock - 1) / info->entriesPerBlock;
            int start = 1, done = 0;
            BF_Block *l2;
            BF_Block_Init(&l2);
            for(int lb = first2; lb < first2 + num2 && !done; lb++){
                CALL_BF(BF_GetBlock(fd, lb, l2));
                ISAM_IOs++; // block του 2ου επιπέδου
                char *d = BF_Block_GetData(l2);
                int cnt = get_count(d);
                for(int i = 0; i < cnt; i++){
                    char *ent = entry_at(d, info, i);
                    if(compare_keys(ent, key, info->attrlen) < 0)
                        memcpy(&start, ent + info->attrlen, INT_SZ);
                    else{
                        done = 1;
                        break;
                    }
                }
                CALL_BF(BF_UnpinBlock(l2));
            }
            BF_Block_Destroy(&l2);
            info->iter_block = start;
        }
    }

    int entry_size = info->attrlen + INT_SZ; // key + blockID
    BF_Block *block;
    BF_Block_Init(&block);

    while(info->iter_block <= info->NumBlocks){ // από το block που σταματησε
        CALL_BF(BF_GetBlock(fd, info->iter_block, block));
        if(info->iter_slot == 0) // πρώτη φορά σε αυτό το block, αλλιώς είναι ήδη στο buffer
            ISAM_IOs++;
        char *data = BF_Block_GetData(block);
        int n = get_count(data); // πόσα entries στο block

        while(info->iter_slot < n){ // από τη θέση που σταμάτησε
            char *e = data + INT_SZ + info->iter_slot * entry_size;
            info->iter_slot++; //ο iterator προχωρά στο επόμενο slot

            int cmp = compare_keys(e, key, info->attrlen);

            // ταξινομημένο: πέρασε το εύρος, δεν υπάρχουν άλλα
            if(info->isSorted && ((operation == 1 && cmp > 0) || (operation == 2 && cmp >= 0))){
                CALL_BF(BF_UnpinBlock(block));
                BF_Block_Destroy(&block);
                it_active[fd] = 0;
                Error_Code = ISAM_EOVAL;
                return ISAM_EOVAL;
            }

            if((operation == 1 && cmp == 0) || // equal
               (operation == 2 && cmp < 0) || // less than
               (operation == 3 && cmp > 0)){ // greater than
                int bid;
                memcpy(&bid, e + info->attrlen, INT_SZ); // blockID του data file
                if(operation == 1 && bid == it_last_bid[fd]) // equal: το ίδιο block μία φορά
                    continue;
                it_last_bid[fd] = bid;
                *retBlockID = bid;
                CALL_BF(BF_UnpinBlock(block)); //found: unnpin first
                BF_Block_Destroy(&block);
                return ISAM_OK;
            }
        }

        CALL_BF(BF_UnpinBlock(block));
        info->iter_block++; // επόμενο block
        info->iter_slot = 0; // από την αρχή
    }

    info->iter_block = 1; //τέλος iterator
    info->iter_slot = 0; // από την αρχή
    it_active[fd] = 0; // η επόμενη κλήση ξεκινά νέα αναζήτηση
    BF_Block_Destroy(&block);
    Error_Code = ISAM_EOVAL;
    return ISAM_EOVAL;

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