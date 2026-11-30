#define _GNU_SOURCE

#include <errno.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <stdint.h>
#include <pthread.h>
#include <stdarg.h>
#include <limits.h>
#include <pwd.h>

#include "share.h"

#define INITIAL_MAXIMUM 1024

uint allocationsMaximum = INITIAL_MAXIMUM;
uint allocationsAmount = 0;

void** allocations;

File** files;

pthread_t* threads;

pthread_t mainThread;

atomic_bool criticalFailure = false;

int filesCount;

ErrorState* errors = NULL;

pthread_mutex_t errorMutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t allocMutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t stringMutex = PTHREAD_MUTEX_INITIALIZER;

short threadCount = 0;

char* homeDir;

typedef struct {
    void* key;
    uint32_t index;
    bool occupied;
    bool deleted;
} AllocSlot;

typedef struct {
    int str;
    size_t length;

    uint64_t hash;
    bool occupied;
} StringSlot;

StringSlot* stringSlots;

size_t stringTableCapacity = 0;
uint stringSlotsAmount = 0;

char* strings;
size_t stringsCapacity = 0;
size_t stringsCur = 0;

size_t allocTableCapacity = 0;
AllocSlot* allocTable;
size_t deletedCount = 0;

void finish(uint filesAmount, int code) {
    pthread_mutex_destroy(&errorMutex);
    pthread_mutex_destroy(&allocMutex);
    pthread_mutex_destroy(&stringMutex);
    
    for(int i = 0; i < filesAmount; i++) {
        munmap((void*)files[i]->file, files[i]->fileSize);
        close(files[i]->fd);
    }

    for(int i = 0; i < allocationsAmount; i++) {
        free(allocations[i]);
    }

    free(allocations);
    free(allocTable);

    exit(code);
}

#define FNV_OFFSET 14695981039346656037ULL
#define FNV_PRIME 1099511628211ULL

#define GOLDEN_RATIO_64 11400714819323198485ULL

uint64_t hash(const void* data, size_t length) {
    const uint8_t* bytes = (const uint8_t*)data;
    uint64_t hashValue = FNV_OFFSET;

    for(size_t i = 0; i < length; i++) {
        hashValue ^= bytes[i];
        hashValue *= FNV_PRIME;
    }
    return hashValue;
}

uint32_t findAllocation(void* ptr) {
    if (allocTableCapacity == 0) return 0;

    uint64_t hashValue = ((uintptr_t)ptr) * GOLDEN_RATIO_64;
    uint32_t index = hashValue % allocTableCapacity;
    int firstDeletedSlot = -1;
    uint32_t probes = 0;

    while ((allocTable[index].occupied || allocTable[index].deleted) && probes < allocTableCapacity) {
        if (allocTable[index].key == ptr && !allocTable[index].deleted) {
            return index;
        }

        if (allocTable[index].deleted && firstDeletedSlot == -1) {
            firstDeletedSlot = index;
        }

        index = (index + 1) % allocTableCapacity;
        probes++;
    }
    
    if (firstDeletedSlot != -1) {
        return (uint32_t)firstDeletedSlot;
    }

    return index;
}

void rehashAllocationsTable() {
    size_t oldCapacity = allocTableCapacity;
    AllocSlot* oldTable = allocTable;
    allocTableCapacity = (allocTableCapacity == 0) ? INITIAL_MAXIMUM : allocTableCapacity * 2;

    allocTable = calloc(allocTableCapacity, sizeof(AllocSlot));
    if (allocTable == NULL) {
        fprintf(stderr, "\033[91mOut of Memory: unable to rehash!\033[0m\n");
        finish(filesCount, 1);
    }

    deletedCount = 0;

    for (size_t i = 0; i < oldCapacity; i++) {
        if (oldTable[i].occupied && !oldTable[i].deleted) {
            uint32_t newSlot = findAllocation(oldTable[i].key);
            allocTable[newSlot].key = oldTable[i].key;
            allocTable[newSlot].index = oldTable[i].index;
            allocTable[newSlot].occupied = true;
            allocTable[newSlot].deleted = false;
        }
    }

    if (oldTable) {
        free(oldTable);
    }
}

void* allocate(int amount, int size) {
    pthread_mutex_lock(&allocMutex);

    if(criticalFailure) {
        pthread_mutex_unlock(&allocMutex);
        pthread_exit(NULL);
    }

    if (allocations == NULL) {
        allocations = malloc(allocationsMaximum * sizeof(void*));
    }

    void* mem = calloc(amount, size);
    if (mem == NULL) {
        fprintf(stderr, "\033[91mOut of Memory: unable to allocate!\0330m");

        criticalFailure = true;
        pthread_mutex_unlock(&allocMutex);
        pthread_exit(NULL);
    }

    if (allocationsAmount >= allocationsMaximum) {
        allocationsMaximum += INITIAL_MAXIMUM;
        void* temp = realloc(allocations, allocationsMaximum * sizeof(void*));
        if(temp == NULL) {
            fprintf(stderr, "\033[91mOut of Memory: unable to allocate!\0330m");
            finish(filesCount, 1);
        }
        allocations = temp;
    }

    if (allocTableCapacity == 0 || ((float)(allocationsAmount + deletedCount) / allocTableCapacity) >= 0.75) rehashAllocationsTable();

    allocations[allocationsAmount] = mem;
    allocationsAmount++;

    uint32_t slot = findAllocation(mem);
    allocTable[slot].key = mem;
    allocTable[slot].index = allocationsAmount - 1;
    allocTable[slot].occupied = true;
    allocTable[slot].deleted = false;

    pthread_mutex_unlock(&allocMutex);

    return mem;
}

void* reallocate(void* ptr, size_t size) {
    pthread_mutex_lock(&allocMutex);

    if(criticalFailure) {
        pthread_mutex_unlock(&allocMutex);
        if(pthread_self() != mainThread) pthread_exit(NULL);

        exit(1);
    }

    uint32_t slot = findAllocation(ptr);
    
    if (!allocTable[slot].occupied || allocTable[slot].deleted) {
        fprintf(stderr, "\033[91mAllocation not found. Unable to resize.\n\033[0m");
        pthread_mutex_unlock(&allocMutex);
        return NULL;
    }

    uint32_t arrayIndex = allocTable[slot].index;
    
    void* temp = realloc(ptr, size);
    if(temp == NULL) {
        fprintf(stderr, "\033[91mOut of Memory: unable to allocate!\033[0m");
        
        criticalFailure = true;
        pthread_mutex_unlock(&allocMutex);
        pthread_exit(NULL);
    }

    allocations[arrayIndex] = temp;

    if (temp != ptr) {
        allocTable[slot].deleted = true;
        deletedCount++;
        
        uint32_t newSlot = findAllocation(temp);
        allocTable[newSlot].key = temp;
        allocTable[newSlot].index = arrayIndex;
        allocTable[newSlot].occupied = true;
        allocTable[newSlot].deleted = false;
    }

    pthread_mutex_unlock(&allocMutex);

    return temp;
}

void* freeAllocation(void* ptr) {
    if (ptr == NULL) return NULL;

    pthread_mutex_lock(&allocMutex);

    uint32_t slot = findAllocation(ptr);
    
    if (allocTable[slot].occupied && !allocTable[slot].deleted && allocTable[slot].key == ptr) {
        uint32_t arrayIndex = allocTable[slot].index;
        
        free(ptr);

        allocationsAmount--;

        if (arrayIndex != allocationsAmount) {
            void* lastMem = allocations[allocationsAmount];
            allocations[arrayIndex] = lastMem;

            uint32_t movedSlot = findAllocation(lastMem);
            if (allocTable[movedSlot].occupied && !allocTable[movedSlot].deleted) {
                allocTable[movedSlot].index = arrayIndex;
            }
        }

        allocTable[slot].deleted = true;
        deletedCount++;
    }

    pthread_mutex_unlock(&allocMutex);
    return NULL;
}

Vector* vector(size_t elementSize, unsigned int initialCapacity) {
    Vector* vec = (Vector*) allocate(sizeof(Vector), 1);
    vec->elementSize = elementSize;

    vec->data = allocate(initialCapacity, elementSize);
    vec->count = 0;
    vec->capacity = initialCapacity;

    return vec;
}

void* push(Vector* vec, void* val) {
    tryAllocate:
        if (vec->count < vec->capacity) {
            memcpy((char*) vec->data + vec->count * vec->elementSize, val, vec->elementSize);
            vec->count++;
        } else {
            vec->data = reallocate(vec->data, (vec->capacity *= 2) * vec->elementSize);
            goto tryAllocate;
        }

    return val;
}

uint findStringSlot(char* str, int length, uint64_t hashValue) {
    if (stringTableCapacity == 0) return 0;

    uint32_t index = hashValue % stringTableCapacity;

    uint32_t probes = 0;

    while (stringSlots[index].occupied == true && probes < stringTableCapacity) {
        if (stringSlots[index].hash == hashValue &&
            stringSlots[index].length == length &&
            memcmp(&strings[stringSlots[index].str], str, length) == 0) {

            return index;
        }

        index = (index + 1) % stringTableCapacity;
        probes++;
    }

    return index;
}

void rehashStringTable() {
    size_t oldCapacity = stringTableCapacity;
    StringSlot* oldStringSlots = stringSlots;
    stringTableCapacity = stringTableCapacity == 0 ? INITIAL_MAXIMUM : stringTableCapacity * 2;

    stringSlots = allocate(stringTableCapacity, sizeof(StringSlot));

    for (size_t i = 0; i < oldCapacity; i++) {
        if (oldStringSlots[i].occupied) {
            uint32_t newSlot = findStringSlot(&strings[oldStringSlots[i].str], oldStringSlots[i].length, oldStringSlots[i].hash);
            stringSlots[newSlot] = oldStringSlots[i];
            stringSlots[newSlot].hash = oldStringSlots[i].hash;
        }
    }

    if (oldStringSlots) {
        freeAllocation(oldStringSlots);
    }
}

int internString(char* str, int length) {
    pthread_mutex_lock(&stringMutex);

    if (stringTableCapacity == 0 || ((float)stringSlotsAmount / stringTableCapacity) >= 0.75) rehashStringTable();

    uint64_t hashValue = hash(str, length);
    uint32_t index = findStringSlot(str, length, hashValue);

    if (stringSlots[index].occupied) {
        pthread_mutex_unlock(&stringMutex);
        return stringSlots[index].str;
    }

    if (stringsCapacity == 0 || stringsCur >= stringsCapacity) strings = reallocate(strings, stringsCapacity == 0 ? INITIAL_MAXIMUM : (stringsCapacity *= 2));
    stringsCapacity = INITIAL_MAXIMUM;

    int requiredCapacity = stringsCur + length + 1;

    if (requiredCapacity > stringsCapacity) {
        strings = reallocate(strings, stringsCapacity *= 2);
        if (requiredCapacity > stringsCapacity) {
            strings = reallocate(strings, requiredCapacity);
            stringsCapacity = requiredCapacity;
        }
    }
    strncpy(&strings[stringsCur], str, length);

    strings[stringsCur + length] = '\0';

    stringsCur += (length + 1);

    stringSlots[index].str = (int)stringsCur - length - 1;

    stringSlots[index].length = length;
    stringSlots[index].hash = hashValue;
    stringSlots[index].occupied = true;

    stringSlotsAmount++;

    pthread_mutex_unlock(&stringMutex);
    return stringSlots[index].str;
}

char *tokenTypeLabels[] = {
    [TOKEN_IDENTIFIER] = "IDENTIFIER",
    [TOKEN_LITERAL] = "LITERAL",
    [TOKEN_TYPE] = "TYPE",

    [TOKEN_PIPE] = "PIPE",
    [TOKEN_ASSIGN_PIPE] = "ASSIGN_PIPE",
    [TOKEN_ASSIGN_OP] = "ASSIGN_OP (neutral)",
    [TOKEN_ASSIGN_OP_LEFT] = "ASSIGN_OP (left)",
    [TOKEN_ASSIGN_OP_RIGHT] = "ASSIGN_OP (right)",
    [TOKEN_DOT] = "DOT",
    [TOKEN_COMMA] = "COMMA",
    [TOKEN_COLON] = "COLON",
    [TOKEN_SEMICOLON] = "SEMICOLON",
    [TOKEN_BUCKET] = "BUCKET",
    [TOKEN_DOLLAR] = "DOLLAR",

    [TOKEN_BRACE] = "BRACE",
    [TOKEN_PAREN] = "PAREN",
    [TOKEN_BRACKET] = "BRACKET",
    [TOKEN_ANGLE] = "ANGLE",

    [TOKEN_OP] = "OP",

    [TOKEN_EQUAL] = "EQUAL",
    [TOKEN_QMARK] = "QMARK",
    [TOKEN_OCTOTHROPE] = "OCTOTHROPE",
    [TOKEN_AMPERSAND] = "AMPERSAND",
    [TOKEN_ELLIPSIS] = "ELLIPSIS",
    [TOKEN_SCOPE_RESOLVE] = "SCOPE_RESOLUTION",
    [TOKEN_MACRO_PLACEHOLDER_T] = "MACRO_PLACEHOLDER (token-level)",
    [TOKEN_MACRO_PLACEHOLDER_N] = "MACRO_PLACEHOLDER (node-level)",

    [TOKEN_EOF] = "EOF",
    [TOKEN_UNKNOWN] = "UNKNOWN"
};

char *stateTypeLabels[] = {
    [NONE] = "NONE",

    [IDENTIFIER_OBJ] = "OBJ",
    [IDENTIFIER_STRUCT] = "STRUCT",
    [IDENTIFIER_ENUM] = "ENUM",
    [IDENTIFIER_NAMESPACE] = "NAMESPACE",
    [IDENTIFIER_RETURN] = "RETURN",
    [IDENTIFIER_MACRO] = "MACRO",
    [IDENTIFIER_NOT] = "NOT",
    [IDENTIFIER_OR] = "OR",
    [IDENTIFIER_XOR] = "XOR",
    [IDENTIFIER_AND] = "AND",
    [IDENTIFIER_BITWISE] = "BITWISE",
    [IDENTIFIER_REFERENCE] = "REFERENCE",
    [IDENTIFIER_DEFERENCE] = "DEFERENCE",
    [IDENTIFIER_PRAGMA] = "PRAGMA",
    [IDENTIFIER_DIRECTIVE] = "DIRECTIVE",
    [IDENTIFIER_EVAL] = "EVAL",

    [PRAGMA_TARGET] = "TARGET",
    [PRAGMA_OPTIMIZE] = "OPTIMIZE",
    [PRAGMA_DIAGNOSTIC] = "DIAGNOSTIC",
    [PRAGMA_QUIET] = "QUIET",
    [PRAGMA_STRICT] = "STRICT",

    [TYPE_INT] = "INT",
    [TYPE_CHAR] = "CHAR",
    [TYPE_FLOAT] = "FLOAT",
    [TYPE_DOUBLE] = "DOUBLE",
    [TYPE_BOOL] = "BOOL",
    [TYPE_CONST] = "CONST",
    [TYPE_POINTER] = "POINTER",
    [TYPE_PRIVATE] = "PRIVATE",

    [LITERAL_NUMBER] = "NUMBER",
    [LITERAL_STRING] = "STRING",
    [LITERAL_CHAR] = "CHAR",

    [OP_PLUS] = "PLUS",
    [OP_MINUS] = "MINUS",
    [OP_MULTIPLICATION] = "MULTIPLICATION",
    [OP_DIVISION] = "DIVISION",
    [OP_EXPONENT] = "EXPONENT",
    [OP_MODULO] = "MODULO",
    [OP_INCREMENT] = "INCREMENT",
    [OP_DECREMENT] = "DECREMENT",

    [LEFT] = "LEFT",
    [RIGHT] = "RIGHT"
};

const char* fetchTokenTypeString(TokenType type) {
    if (type >= 0 && type <= TOKEN_UNKNOWN) {
        return tokenTypeLabels[type];
    }
    return "UNKNOWN_TOKEN";
}

const char* fetchTokenStateString(StateType type) {
    if (type >= 0 && type <= RIGHT) {
        return stateTypeLabels[type];
    }
    return "UNKNOWN_STATE";
}

ErrorState* initErrorReports(){
    ErrorState* initErrors = allocate(1, sizeof(ErrorState));

    initErrors->errorCapacity = 4;
    initErrors->errorCount = 0;
    initErrors->errorArray = allocate(initErrors->errorCapacity, sizeof(Error));

    return initErrors;
}

const char* errorTemplates[] = {
    [ERROR_UNTERMINATED] = "Unterminated %s.",
    [ERROR_UNKNOWN_CHARACTER] = "\'%c\' is an unknown character and is not allowed.",
    [ERROR_EXPECTED] = "Expected %s, but received %s.",
    [ERROR_EMPTY] = "Empty %s. It should not be empty."
};

void throwError(char* filename, int fileSize, const char* file, TokenLocation location, ErrorType errorCode, int info, ErrorClass errorClass, ...) {
    pthread_mutex_lock(&errorMutex);

    if(errors->errorCount == errors->errorCapacity) {
        errors->errorCapacity += 4;
        errors->errorArray = reallocate(errors->errorArray, errors->errorCapacity * sizeof(Error));
    }

    errors->errorArray[errors->errorCount].filename = filename;

    errors->errorArray[errors->errorCount].file = file;
    errors->errorArray[errors->errorCount].fileSize = fileSize;

    const char* formatTemplate = errorTemplates[errorCode];

    va_list args;
    va_start(args, errorClass);

    va_list argsCopy;
    va_copy(argsCopy, args);

    int size = vsnprintf(NULL, 0, formatTemplate, args);

    errors->errorArray[errors->errorCount].context = allocate(size + 1, sizeof(char));

    vsnprintf(errors->errorArray[errors->errorCount].context, size + 1, formatTemplate, argsCopy);

    va_end(args);
    va_end(argsCopy);
    
    errors->errorArray[errors->errorCount].errorType = errorCode;
    errors->errorArray[errors->errorCount].info = info;
    errors->errorArray[errors->errorCount].errorClass = errorClass;

    errors->errorArray[errors->errorCount].location = location;

    errors->errorCount++;

    pthread_mutex_unlock(&errorMutex);
}

void displayErrors(){
    for(size_t i = 0; i < errors->errorCount; i++) {
        switch (errors->errorArray[i].errorClass) {
            case ERROR: printf("\033[1;31m[ERROR] ");       break;
            case WARNING: printf("\033[1;33m[WARNING] ");   break;
            case INFO: printf("\033[1;34m[INFO] ");         break;
            }

            printf("%s\nIn file '%s' in line %d column %d:\n\n",
                   errors->errorArray[i].context,
                   errors->errorArray[i].filename,
                   errors->errorArray[i].location.line,
                   errors->errorArray[i].location.column);

            const char* file = errors->errorArray[i].file;
            const int loc = errors->errorArray[i].location.loc;
            const int len = errors->errorArray[i].location.length;

            const int fileSize = errors->errorArray[i].fileSize;

            int start = loc;
            while (start > 0 && file[start - 1] != '\n') start--;

            int end = loc;
            while (end < fileSize && file[end] != '\n') end++;

            printf("%.*s\n", end - start, &errors->errorArray[i].file[start]);

            for (int j = start; j < loc; j++) {
                if (file[j] == '\t') {
                    printf("\t");
                } else {
                    printf(" ");
                }
            }

            for(int j = 0; j < len && file[loc + j] != '\n'; j++) printf("^");

            printf("\033[0m\n\n");
    }
}

int checkLABscript() {
    homeDir = getenv("HOME");
    if (!homeDir) {
        homeDir = getpwuid(getuid())->pw_dir;
    }

    char dirPath[3][PATH_MAX];

    snprintf(dirPath[0], sizeof(dirPath[0]), "%s/.LABscript", homeDir);
    snprintf(dirPath[1], sizeof(dirPath[1]), "%s/.LABscript/config", homeDir);
    snprintf(dirPath[2], sizeof(dirPath[2]), "%s/.LABscript/plugins", homeDir);

    struct stat st[3];

    if (stat(dirPath[0], &st[0]) == 0) {
        if (!S_ISDIR(st[0].st_mode)) {
            printf("\033[1;31m[ERROR] LABscript Path already exists, but is not a directory. Remove file to generate .LABscript directory.\033[0m\n");
            finish(0, 1);
        }
    } else if (mkdir(dirPath[0], 0755) != 0) {
        printf("\033[1;31m[ERROR] Unable to create directory \".LABscript\".\033[0m\n");
        finish(0, 1);
    }

    if (stat(dirPath[1], &st[1]) == 0) {
        if (!S_ISDIR(st[1].st_mode)) {
            printf("\033[1;31m[ERROR] Config Path already exists, but is not a directory. Remove file to generate config directory.\033[0m\n");
            finish(0, 1);
        }
    } else if (mkdir(dirPath[1], 0755) != 0) {
        printf("\033[1;31m[ERROR] Unable to create directory \"config\".\033[0m\n");
    }

    char configFilePath[PATH_MAX];
    snprintf(configFilePath, sizeof(configFilePath), "%s/config.json", dirPath[1]);
    FILE *configFile = fopen(configFilePath, "wx");

    if (errno != EEXIST) {
        if (configFile == NULL) {
            printf("\033[1;31m[ERROR] Unable to create config file.\033[0m\n");
            finish(0, 1);
        }

        fprintf(configFile, ""); // TODO: add example config

        fclose(configFile);
    }

    if (stat(dirPath[2], &st[2]) == 0) {
        if (!S_ISDIR(st[2].st_mode)) {
            printf("\033[1;31m[ERROR] Plugins Path already exists, but is not a directory. Remove file to generate plugins directory.\033[0m\n");
            finish(0, 1);
        }
    } else if (mkdir(dirPath[2], 0755) != 0) {
        printf("\033[1;31m[ERROR] Unable to create directory \"plugins\".\033[0m\n");
        finish(0, 1);
    }

    return 0;
}

char* mmapInit(int fileDescriptor, size_t *fileSize){
    struct stat sb;
    if(fstat(fileDescriptor, &sb) == -1){fprintf(stderr, "Error finding file stats\n");
        exit(1);}
    *fileSize = sb.st_size;

    char* mappedFile = mmap(NULL, sb.st_size, PROT_READ, MAP_PRIVATE, fileDescriptor, 0);

    if (mappedFile == MAP_FAILED) {
        fprintf(stderr, "\033[31mError mapping file\0330m");
        close(fileDescriptor);
        finish(filesCount, 1);
    }

    madvise(mappedFile, sb.st_size, MADV_SEQUENTIAL | MADV_WILLNEED);

    return mappedFile;
}

File* initFile(char* filename){
    File* newFile = allocate(1, sizeof(File));

    char buf[PATH_MAX];

    char *res = realpath(filename, buf);
    if (res) {
        newFile->filename = res;
    } else {
        switch (errno) {
            case EACCES:
                fprintf(stderr, "Error: Permission denied.\n");
                break;
            case ENAMETOOLONG:
                fprintf(stderr, "Error: File name too long.\n");
                break;
            case ENOENT:
                fprintf(stderr, "Error: No such file or directory.\n");
                break;
        }

        finish(filesCount, 1);
    }

    newFile->fd = open(newFile->filename, O_RDONLY);

    if (newFile->fd == -1) {
        fprintf(stderr, "\033[31mError opening file(s)\n");
        freeAllocation(newFile);
        exit(1);
    }

    newFile->file = mmapInit(newFile->fd, &newFile->fileSize);

    char* base = basename(buf);
    size_t len = strlen(base);

    newFile->filename = allocate(len + 1, sizeof(char));

    strcpy(newFile->filename, base);

    newFile->parser = NULL;

    return newFile;
}

void* fileProcessor(void* file){
    ((File*)file)->parser = initParser(((File*)file)->filename, ((File*)file)->fileSize, ((File*)file)->file);
    parse((File*)file);

    return NULL;
}

typedef const char* (*FetchABIhashFunc)(void);
typedef void (*InitPluginFunc)(GlobalScope*);

bool loadPlugin(const char* filePath, GlobalScope* globalScope) {
    void* handle = dlopen(filePath, RTLD_NOW);
    if (!handle) {
        fprintf(stderr, "\033[91m%s\0330m", dlerror());
        return false;
    }

    const char* error;

    FetchABIhashFunc fetchABIhash = (FetchABIhashFunc) dlsym(handle, "fetchABIhash");
    if ((error = dlerror()) != NULL) {
        fprintf(stderr, "\033[91m%s\0330m", dlerror());
        return false;
    }

    if (strcmp(fetchABIhash(), ABI_HASH) != 0) {
        fprintf(stderr, "\033[91mPlugin's LABscript version does not match current version. Ensure that the current LABscript version matches current version.\n \0330m");
        return false;
    }

    InitPluginFunc initPlugin = (InitPluginFunc) dlsym(handle, "initPlugin");
    if ((error = dlerror()) != NULL) {
        fprintf(stderr, "\033[91m%s\0330m", dlerror());
        return false;
    }

    initPlugin(globalScope);
    return true;
}


int main(int argc, char *argv[]) {
    if (getuid() != geteuid()) {
        printf("\033[1;31mCurrently running with sudo. Do not run with sudo.\n");
    }
    // TODO: change to allow different options (e.g. "--help", "--version")
    if(argc < 2) {
        fprintf(stderr, "Usage: %s <filename>\n", argv[0]);
        exit(1);
    }

    checkLABscript();

    char filePath[PATH_MAX];

    sprintf(filePath, "%s/.LABscript/plugins/", homeDir);

    DIR* plugins = opendir(filePath);

    if (plugins == NULL) {
        fprintf(stderr, "\033[91mAn error occured when trying to open the plugins directory.\0330m");
        exit(1);
    }

    struct dirent* plugin;

    while (plugin = readdir(plugins)) {
        if (strcmp(".", plugin->d_name) == 0 || strcmp("..", plugin->d_name) == 0) continue;
        if (plugin->d_type == DT_DIR) continue;

        sprintf(filePath, "%s/.LABscript/plugins/%s", homeDir, plugin->d_name);



    }

    filesCount = argc - 1;

    allocations = malloc(allocationsMaximum * sizeof(void*));
    if (allocations == NULL) {
        fprintf(stderr, "\033[91mOut of Memory: unable to allocate!\0330m");
        exit(1);
    }

    allocTable = calloc(allocTableCapacity, sizeof(AllocSlot));
    if (allocTable == NULL) {
        fprintf(stderr, "\033[91mOut of Memory: unable to allocate!\0330m");
        exit(1);
    }

    mainThread = pthread_self();

    errors = initErrorReports();

    files = allocate(filesCount, sizeof(File*) );

    threads = allocate(filesCount , sizeof(pthread_t));

    stringSlots = allocate(stringTableCapacity, sizeof(StringSlot));

    strings = allocate(stringsCapacity, sizeof(char));

    for(int i = 0; i < filesCount; i++) {
        File* currentFile = initFile(argv[i+1]);
        files[i] = currentFile;

        int status = pthread_create(&threads[i], NULL, fileProcessor, (void*)currentFile);
        if(status != 0) {
            printf("Error Spawning Thread");
            finish(filesCount, 1);
        }
        threadCount++;
    }

    for(int i = 0; i < threadCount; i++) {
        pthread_join(threads[i], NULL);
    }

    if(criticalFailure) {
        finish(filesCount, 1);
    }

    for(int i = 0; i < filesCount; i++) {
        showAST(files[i]->parser, (ASTNode*)(files[i]->parser->AST), 0);
    }

    displayErrors();
    finish(filesCount, 0);
}
