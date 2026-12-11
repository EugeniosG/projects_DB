#ifndef ISAM_FILE_H
#define ISAM_FILE_H

#include "bf.h"

typedef ISAM_ErrorCode{
    ISAM_OK,
    ISAM_ERROR,
    ISAM_EOF,
    ISAM_EOVAL
} ISAM_ErrorCode;

typedef struct isam_info{
    
};

ISAM_ErrorCode ISAM_CreateIndex(
    const char *fileName, /* όνομα αρχείου δεδομένων */
    const chat *attrName, /* όνομα domain που θα χρησιμοποιηθεί στο .isam index */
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
    void *entryBlockID,/* τιμή που περιγράφει το blocκID της σελιδας που η εγγραφή με το κλειδί 
                          entryValue βρίσκεται στο αρχείο δεδομένων */
);

ISAM_ErrorCode ISAM_SortAscending(
    int IndexFileDesc /*αναγνωρ. αριθμός ανοίγματος αρχείου */ 
);

ISAM_ErrorCode ISAM_GetNextEntry(
    int IndexFileDesc, /* αναγν. αριθμός ανοίγματος αρχείου index */
    void *value, /* τιμή του πεδίου-κλειδιού για σύγκριση */
    int operation, /* αριθμ.τιμή τελεστή για index read */
    int *retBlοkID /* επιστρέφει το blockID της σελίδας δεδομένων που περιέχει εγγραφή με κλειδί value */
);

void ISAM_PrintError(
    char *ErrorString /* error string για εκτύπωση */
);

void ISAM_Close();

#endif