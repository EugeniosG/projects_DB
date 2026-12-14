#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bf.h"
#include "hp_file.h"
#include "isam_file.h"
#include "record.h"

/* Τα αρχεία βάσης δημιουργούνται στον κατάλογο DBs/ του project */
#define DB_DIR "DBs/"

/*
 * O driver της ασκησης 2.
 *
 * Δημιουργία αρχείου δεδομένων και index ISAM στο πεδίο -d
 * (0 id, 1 firstname, 2 lastname, 3 postcode, 4 city):
 *
 *     ./bin/myisam -i inputfile.txt -r customers -d 0
 *
 * Αναζήτηση με ISAM (-o 1 EQUAL, 2 LESS THAN, 3 GREATER THAN,
 * -y μόνο το πλήθος των εγγραφών):
 *
 *     ./bin/myisam -r customers -x customers-id.isam -o 1 -v 34
 *
 * Χωρίς -x η αναζήτηση γίνεται σειριακά στο αρχείο δεδομένων.
 * Κάθε γραμμή του αρχείου εισόδου είναι μία εγγραφή με κόμματα:
 *
 *     64,Giannis,Georgiou,10551,Athens απο input_100.txt
 */

//ίδια λογική με την compare_keys του isam_file.c
//1 αν το πεδίο domain της εγγραφής ικανοποιεί τη συνθήκη op με το value, αλλιώς 0
int match(Record *r, int domain, int op, char *value) {
  int cmp;
  if (domain == 0 || domain == 3) { // id ή postcode, αριθμοί
    int x = (domain == 0) ? r->id : r->postcode;
    int v = atoi(value);
    if (x < v) cmp = -1;
    else if (x > v) cmp = 1;
    else cmp = 0;
  } else if (domain == 1) {
    cmp = strcmp(r->firstname, value);
  } else if (domain == 2) {
    cmp = strcmp(r->lastname, value);
  } else {
    cmp = strcmp(r->city, value);
  }

  if (op == 1) return cmp == 0; //equal
  if (op == 2) return cmp < 0; //less than
  return cmp > 0; //greater tham
}

int main(int argc, char *argv[]) {
  char *input = NULL; // -i αρχείο εισόδου
  char *rel = NULL; // -r όνομα αρχείου δεδομένων
  char *xname = NULL; // -x αρχείο index
  char *value = NULL; // -v τιμή αναζήτησης
  int domain = 0; // -d πεδίο, default 0 = id
  int op = 1; // -o τελεστής, default 1 = EQUAL
  int only_count = 0; // -y μόνο το πλήθος

  for (int i = 1; i < argc; i++) { // διαβάζει τις σημαίες με όποια σειρά
    if (strcmp(argv[i], "-i") == 0 && i + 1 < argc)
      input = argv[++i];
    else if (strcmp(argv[i], "-r") == 0 && i + 1 < argc)
      rel = argv[++i];
    else if (strcmp(argv[i], "-d") == 0 && i + 1 < argc)
      domain = atoi(argv[++i]);
    else if (strcmp(argv[i], "-x") == 0 && i + 1 < argc)
      xname = argv[++i];
    else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc)
      op = atoi(argv[++i]);
    else if (strcmp(argv[i], "-v") == 0 && i + 1 < argc)
      value = argv[++i];
    else if (strcmp(argv[i], "-y") == 0)
      only_count = 1;
    else
      return EXIT_FAILURE;
  }

  if (rel == NULL || domain < 0 || domain > 4 || op < 1 || op > 3) // -r πάντα, -d 0..4, -o 1..3
    return EXIT_FAILURE;

  char *attr_name[5] = {"id", "firstname", "lastname", "postcode", "city"}; // σειρά του -d
  int attr_len[5] = {4, 25, 20, 4, 20}; //μήκη από την εκφώνηση

  char datafile[256];
  sprintf(datafile, "%s%s", DB_DIR, rel); //π.χ. DBs/customers

  BF_Init(LRU); // ξεκινάει BF με αντικατάσταση LRU

  if (input != NULL) { // -i: δημιουργία data file και index
    char indexfile[300]; //-Wformat-overflow λόγω του -firstname.isam 
    sprintf(indexfile, "%s-%s.isam", datafile, attr_name[domain]); // π.χ DBs/customers-id.isam

  remove(datafile);
    remove(indexfile);
    FILE *in = fopen(input, "r"); //ανοίγει το αρχείο γαι read
    if (in == NULL)
      return EXIT_FAILURE;

    int fd, ifd; // fd του heap file και του index
    if (HP_CreateFile(datafile) != HP_OK)
      return EXIT_FAILURE;
    HP_OpenFile(datafile, &fd); //open heap file κ πάρε fd

    if (ISAM_CreateIndex(datafile, attr_name[domain], attr_len[domain]) != ISAM_OK) {
      ISAM_PrintError("ISAM_CreateIndex");
      return EXIT_FAILURE;
    }
    ISAM_OpenIndexFile(indexfile, &ifd);

    Record r;
    void *key[5] = {&r.id, r.firstname, r.lastname, &r.postcode, r.city}; // πεδία του r με τη σειρά του -d

    while (fscanf(in, "%d,%24[^,],%19[^,],%d,%19[^\n]", //id,firstname,lastname,postcode,city
                  &r.id, r.firstname, r.lastname, &r.postcode, r.city) == 5) { //οσο βγάζει 5 υπάρχει εγγραφή
      HP_InsertEntry(fd, r); // insert στο heap file
      int bid;
      BF_GetBlockCounter(fd, &bid);
      bid = bid - 1; // η εγγραφή μπήκε στο τελευταίο block του heap
      ISAM_InsertEntry(ifd, key[domain], &bid); //<key, blockID> στο index
    }

    ISAM_SortAscending(ifd); // ταξινόμηση και 2ο επίπεδο μετά τις εισαγωγές

    fclose(in);
    ISAM_CloseIndexFile(ifd);
    HP_CloseFile(fd); // unpin block 0
  }
  
  if (input == NULL && xname == NULL && value == NULL) { // χωρίς -i: index στο αρχείο δεδομένων που υπάρχει ήδη
    char indexfile[300]; // 300 για να χωράει και το -firstname.isam
    sprintf(indexfile, "%s-%s.isam", datafile, attr_name[domain]); // π.χ DBs/customers-city.isam
    remove(indexfile);

    int fd, ifd; // fd του heap file και του index
    if (HP_OpenFile(datafile, &fd) != HP_OK)
      return EXIT_FAILURE;
    if (ISAM_CreateIndex(datafile, attr_name[domain], attr_len[domain]) != ISAM_OK) {
      ISAM_PrintError("ISAM_CreateIndex");
      return EXIT_FAILURE;
    }
    ISAM_OpenIndexFile(indexfile, &ifd);

    Record r;
    void *key[5] = {&r.id, r.firstname, r.lastname, &r.postcode, r.city}; // πεδία του r με τη σειρά του -d
    int nblocks;
    BF_GetBlockCounter(fd, &nblocks);
    for (int b = 1; b < nblocks; b++) // το block 0 είναι τα metadata
      for (int pos = 0; HP_GetEntry(fd, b, pos, &r) == HP_OK; pos++)
        ISAM_InsertEntry(ifd, key[domain], &b); // <key, blockID> στο index

    ISAM_SortAscending(ifd); // ταξινόμηση και 2ο επίπεδο μετά τις εισαγωγές
    ISAM_CloseIndexFile(ifd);
    HP_CloseFile(fd); // unpin block 0
  }

  if (value != NULL) { // -v: αναζήτηση
    int fd;
    int count = 0; // πλήθος εγγραφών που ικανοποιούν τη συνθήκη
    int io = 0; // blocks που διαβάστηκαν για την αναζήτηση
    Record r;
    if (HP_OpenFile(datafile, &fd) != HP_OK)
      return EXIT_FAILURE;

    if (xname == NULL) { // χωρίς -x: σειριακά σε όλο το heap
      int nblocks;
      BF_GetBlockCounter(fd, &nblocks);
      for (int b = 1; b < nblocks; b++) { // το block 0 είναι τα metadata
        io++;
        for (int pos = 0; HP_GetEntry(fd, b, pos, &r) == HP_OK; pos++) {
          if (match(&r, domain, op, value)) {
            count++;
            if (!only_count)
              printRecord(r);
          }
        }
      }
    } 
    
    else { // -x: αναζήτηση με το index
      char indexfile[300];
      sprintf(indexfile, "%s%s", DB_DIR, xname); // π.χ. DBs/customers-id.isam
      for (int d = 0; d < 5; d++) { // το πεδίο βγαίνει από το όνομα του index
        char suffix[32];
        sprintf(suffix, "-%s.isam", attr_name[d]);
        if (strstr(xname, suffix) != NULL)
          domain = d;
      }

      int ifd;
      if (ISAM_OpenIndexFile(indexfile, &ifd) != ISAM_OK) {
        ISAM_PrintError("ISAM_OpenIndexFile");
        return EXIT_FAILURE;
      }

      int v = atoi(value);
      void *key = (domain == 0 || domain == 3) ? (void *)&v : (void *)value; // int ή string, όπως στο index

      int nblocks;
      BF_GetBlockCounter(fd, &nblocks);
      char *seen = calloc(nblocks, 1); // 1 αν το block του heap διαβάστηκε ήδη

      int bid;
      while (ISAM_GetNextEntry(ifd, key, op, &bid) == ISAM_OK) {
        if (seen[bid]) // στα < και > το ίδιο block μπορεί να ξαναέρθει
          continue;
        seen[bid] = 1;
        io++;
        for (int pos = 0; HP_GetEntry(fd, bid, pos, &r) == HP_OK; pos++) {
          if (match(&r, domain, op, value)) {
            count++;
            if (!only_count)
              printRecord(r);
          }
        }
      }
      io += ISAM_IOs; // + τα blocks του .isam
      free(seen);
      ISAM_CloseIndexFile(ifd);
    }

    if (only_count)
      printf("%d\n", count); // -y: μόνο το πλήθος
    printf(">> Total I/Os: %d\n", io);
    HP_CloseFile(fd); // unpin block 0
  }

  ISAM_Close();
  BF_Close(); //κλείνει την BF γραφει στο δίσκο οιτ εκρεμμεί  
  return EXIT_SUCCESS;
}