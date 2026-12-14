#ifndef ISAM_FILE_H
#define ISAM_FILE_H
#define ISAM_BUFFERS_FOR_SORTING 50
#include "bf.h"

#define ISAM_OP_EQUAL   1
#define ISAM_OP_LESS_THAN   2
#define ISAM_OP_GREATER_THAN    3

typedef enum ISAM_ErrorCode{
    ISAM_OK,
    ISAM_ERROR,
    ISAM_EOVAL,
    ISAM_EOF
} ISAM_ErrorCode;

typedef struct ISAM_info{
    char    type[5];    // "ISAM" + \0
    int     attrlen;    // μήκος κλειδιού δε bytes
    int     entriesPerBlock; // ζεύγη [key, blockid] ανα block
    int     NumBlocks;  // αριθμός των block που έχουν entries
    int     LastBlock;  // το id του τελευταίου block που έχει entries
    int     isSorted;   //0 = οχι , 1 = ναι
    int     entries_in_last_block; // πόσα ζεύγη έχει το τελευταίο block
    int     iter_block; // επόμενο block που θα διαβάσει ο iterator
    int     iter_slot;  // επόμενη θέση μέσα στο block

} ISAM_info;

ISAM_ErrorCode ISAM_CreateIndex(
    const char *fileName, /* όνομα αρχείου δεδομένων */
    const char *attrName, /* όνομα domain που θα χρησιμοποιηθεί στο .isam index */
    const int attrLen /* 4 χαρακτήρες για id, 25 χαρακτήρες για firstname, 20 χαρακτήρες για lastname,
                         4 χαρακτήρες για postcode, και 20 χαρακτήρες για city. */
);

ISAM_ErrorCode ISAM_DestroyIndex(
    const char *IndexFileName /* όνομα αρχείου δεικτοδότησης */
);

ISAM_ErrorCode ISAM_OpenIndexFile(
    const char *IndexFileName,/* όνομα αρχείου δεικτοδότησης */
    int *IndexFileDesc /* περιγραφέας αρχείου-index που επιστρέφεται*/ 
);

ISAM_ErrorCode ISAM_CloseIndexFile(
    int IndexFileDesc /*αναγνωρ. αριθμός ανοίγματος αρχείου index */
);

ISAM_ErrorCode ISAM_InsertEntry(
    int IndexFileDesc, /* αναγν. αριθμός ανοίγματος αρχείου index */
    void *entryValue, /* τιμή που εισαγάγεται στο αρχείο index */
    void *entryBlockID /* τιμή που περιγράφει το blocκID της σελιδας που η εγγραφή με το κλειδί 
                           entryValue βρίσκεται στο αρχείο δεδομένων */
);

ISAM_ErrorCode ISAM_SortAscending(
    int IndexFileDesc /*αναγνωρ. αριθμός ανοίγματος αρχείου */ 
);

ISAM_ErrorCode ISAM_GetNextEntry(
    int IndexFileDesc, /* αναγν. αριθμός ανοίγματος αρχείου index */
    void *value, /* τιμή του πεδίου-κλειδιού για σύγκριση */
    int operation, /* αριθμ.τιμή τελεστή για index read */
    int *retBlockID /* επιστρέφει το blockID της σελίδας δεδομένων που περιέχει εγγραφή με κλειδί value */
);

void ISAM_PrintError(
    char *ErrorString /* error string για εκτύπωση */
);

void ISAM_Close();

extern int ISAM_IOs; // blocks του .isam που διάβασε η αναζήτηση
#endif