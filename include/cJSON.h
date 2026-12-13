/*
 * Monochrome PS3 - cJSON Header with 64-bit Integer Support (Phase 3 Part 2)
 * Preserves exact 64-bit Snowflake IDs via valueint64 / valueuint64.
 */

#ifndef CJSON__H
#define CJSON__H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* cJSON Types: */
#define cJSON_Invalid (0)
#define cJSON_False   (1 << 0)
#define cJSON_True    (1 << 1)
#define cJSON_NULL    (1 << 2)
#define cJSON_Number  (1 << 3)
#define cJSON_String  (1 << 4)
#define cJSON_Array   (1 << 5)
#define cJSON_Object  (1 << 6)
#define cJSON_Raw     (1 << 7)

#define cJSON_IsReference 256
#define cJSON_StringIsConst 512

typedef struct cJSON {
    struct cJSON *next;
    struct cJSON *prev;
    struct cJSON *child;
    int           type;
    char         *valuestring;
    int           valueint;
    double        valuedouble;
    char         *string;
    int64_t       valueint64;
    uint64_t      valueuint64;
} cJSON;

/* Parsing & Printing */
cJSON *cJSON_Parse(const char *value);
cJSON *cJSON_ParseWithError(const char *value, const char **return_parse_end);
char  *cJSON_Print(const cJSON *item);
char  *cJSON_PrintUnformatted(const cJSON *item);
void   cJSON_Delete(cJSON *item);

/* Accessors */
int    cJSON_GetArraySize(const cJSON *array);
cJSON *cJSON_GetArrayItem(const cJSON *array, int index);
cJSON *cJSON_GetObjectItem(const cJSON * const object, const char * const string);
cJSON *cJSON_GetObjectItemCaseSensitive(const cJSON * const object, const char * const string);

/* Type Checks */
bool cJSON_IsInvalid(const cJSON * const item);
bool cJSON_IsFalse(const cJSON * const item);
bool cJSON_IsTrue(const cJSON * const item);
bool cJSON_IsBool(const cJSON * const item);
bool cJSON_IsNull(const cJSON * const item);
bool cJSON_IsNumber(const cJSON * const item);
bool cJSON_IsString(const cJSON * const item);
bool cJSON_IsArray(const cJSON * const item);
bool cJSON_IsObject(const cJSON * const item);

/* Creation & Mutation */
cJSON *cJSON_CreateNull(void);
cJSON *cJSON_CreateTrue(void);
cJSON *cJSON_CreateFalse(void);
cJSON *cJSON_CreateBool(bool boolean);
cJSON *cJSON_CreateNumber(double num);
cJSON *cJSON_CreateString(const char *string);
cJSON *cJSON_CreateArray(void);
cJSON *cJSON_CreateObject(void);

bool   cJSON_AddItemToArray(cJSON *array, cJSON *item);
bool   cJSON_AddItemToObject(cJSON *object, const char *string, cJSON *item);
cJSON *cJSON_AddNullToObject(cJSON * const object, const char * const name);
cJSON *cJSON_AddTrueToObject(cJSON * const object, const char * const name);
cJSON *cJSON_AddFalseToObject(cJSON * const object, const char * const name);
cJSON *cJSON_AddBoolToObject(cJSON * const object, const char * const name, const bool boolean);
cJSON *cJSON_AddNumberToObject(cJSON * const object, const char * const name, const double number);
cJSON *cJSON_AddStringToObject(cJSON * const object, const char * const name, const char * const string);

#define cJSON_ArrayForEach(element, array) \
    for (element = (array != NULL) ? (array)->child : NULL; element != NULL; element = element->next)

#ifdef __cplusplus
}
#endif

#endif /* CJSON__H */
