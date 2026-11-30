#ifndef SHARE_H
#define SHARE_H

#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <string.h>
#include <dlfcn.h>
#include <stdint.h>

// TODO: add bitshift operators (>> and <<)

typedef enum {
    LEXER,
    PARSER
} PhaseType;

typedef enum {
    TOKEN_IDENTIFIER,
    TOKEN_LITERAL,
    TOKEN_TYPE,

    TOKEN_PIPE,
    TOKEN_ASSIGN_PIPE,
    TOKEN_ASSIGN_OP,
    TOKEN_ASSIGN_OP_LEFT,
    TOKEN_ASSIGN_OP_RIGHT,

    TOKEN_DOT,
    TOKEN_COMMA,
    TOKEN_COLON,
    TOKEN_SEMICOLON,
    TOKEN_BUCKET,
    TOKEN_DOLLAR,

    TOKEN_BRACE,
    TOKEN_PAREN,
    TOKEN_BRACKET,
    TOKEN_ANGLE,

    TOKEN_OP,

    TOKEN_EQUAL,
    TOKEN_QMARK,
    TOKEN_OCTOTHROPE,
    TOKEN_AMPERSAND,
    TOKEN_ELLIPSIS,
    TOKEN_SCOPE_RESOLVE,
    TOKEN_MACRO_PLACEHOLDER_T,
    TOKEN_MACRO_PLACEHOLDER_N,

    TOKEN_EOF,
    TOKEN_UNKNOWN
} TokenType;

typedef enum {
    NONE,

    IDENTIFIER_OBJ,
    IDENTIFIER_STRUCT,
    IDENTIFIER_ENUM,
    IDENTIFIER_NAMESPACE,
    IDENTIFIER_RETURN,
    IDENTIFIER_MACRO,
    IDENTIFIER_NOT,
    IDENTIFIER_OR,
    IDENTIFIER_XOR,
    IDENTIFIER_AND,
    IDENTIFIER_BITWISE,
    IDENTIFIER_REFERENCE,
    IDENTIFIER_DEFERENCE,
    IDENTIFIER_PRAGMA,
    IDENTIFIER_DIRECTIVE,
    IDENTIFIER_EVAL,

    PRAGMA_TARGET,
    PRAGMA_OPTIMIZE,
    PRAGMA_DIAGNOSTIC,
    PRAGMA_QUIET,
    PRAGMA_STRICT,

    TYPE_INT,
    TYPE_CHAR,
    TYPE_FLOAT,
    TYPE_DOUBLE,
    TYPE_BOOL,
    TYPE_CONST,
    TYPE_POINTER,
    TYPE_PRIVATE,

    LITERAL_NUMBER,
    LITERAL_STRING,
    LITERAL_CHAR,

    OP_PLUS,
    OP_MINUS,
    OP_MULTIPLICATION,
    OP_DIVISION,
    OP_EXPONENT,
    OP_MODULO,
    OP_INCREMENT,
    OP_DECREMENT,

    LEFT,
    RIGHT
} StateType;

typedef struct {
    uint32_t line;
    uint32_t column;
    uint64_t loc;
    int length;
} TokenLocation;

typedef struct Token {
    TokenType type;
    StateType state;

    TokenLocation pos;
} Token;

typedef struct {
    void* data;
    unsigned int count;
    unsigned int capacity;
    size_t elementSize;
} Vector;

typedef struct {
    StateType directiveType;
    TokenLocation loc;
} Directive;

typedef struct {
    Directive directive;

    Vector* args;
} Pragma;

typedef struct {
    Directive directive;

    Token find;
    Token replace;
} Macro;

typedef struct NodePage {
    char* nodesArray;
    size_t capacity;
    size_t offset;

    struct NodePage* next;
} NodePage;

typedef struct {
    NodePage* firstPage;
    NodePage* currentPage;
} NodePages;

typedef enum {
    AST_PROGRAM,

    // Operations & Access
    AST_MEMBER_ACCESS,
    AST_SCOPE_RESOLVE,
    AST_BINARY_OP, // a + b, a - b, a * b, a / b
    AST_UNARY_OP, // a++, a--
    AST_INDEX,
    AST_CAST,
    AST_PIPE,
    AST_ASSIGNMENT,

    // Primitives
    AST_IDENTIFIER,
    AST_SPECIAL_IDENTIFIER,
    AST_KEYWORD,
    AST_NUMBER,
    AST_STRING,
    AST_CHAR,
    AST_LIST,
    AST_PROC,
    AST_BUCKET,
} ASTNodeType;

typedef struct BucketNode BucketNode;

typedef struct ASTNode {
    ASTNodeType type;
    Token mainToken;

    BucketNode* buckets;
} ASTNode;

typedef struct {
    ASTNode base;

    Token cast;

    ASTNode* target;
} CastNode;

typedef struct BucketNode{
    ASTNode base;

    ASTNode** buckets;
    short minimumBucketCount;
    short maximumBucketCount;
} BucketNode;

typedef struct {
    ASTNode base;
    
    ASTNode* left;
    ASTNode* index;
} IndexNode;

typedef struct {
    ASTNode base;

    ASTNode* left;
    Token property;
} MemberAccessNode;

typedef struct {
    ASTNode base;

    ASTNode* left;
    ASTNode* right;
} BinaryOpNode;

typedef struct {
    ASTNode base;

    CastNode* casts;
} IdentifierNode;

typedef struct {
    ASTNode base;
    ASTNode* name;

    CastNode* casts;
} KeywordNode;

typedef struct {
    ASTNode base;

    CastNode* casts;
} LiteralNode;

typedef struct {
    ASTNode base;

    ASTNode** statements;
    uint32_t statementCount;
} ProcNode;

typedef struct {
    ASTNode base;

    ASTNode** statements;
    uint32_t statementCount;
} ProgramNode;

typedef struct {
    ASTNode base;

    ASTNode* target;
} CompileTimeNode;

typedef struct {
    ASTNode base;
    ASTNode* operand;
    bool isPostfix;
} UnaryOpNode;

typedef struct {
    ASTNode base;

    CastNode* casts;
    
    ASTNode** elements;
    uint32_t elementCount;
} ListNode;

typedef struct {
    unsigned short start;
    unsigned short end;
    StateType direction;
} PipelineUnit;

typedef struct {
    ASTNode base;

    PipelineUnit* units;
    unsigned short unitCount;

    ASTNode** elements;
    unsigned short elementsCount;

    StateType* directions;
} PipelineNode;

typedef struct {
    ASTNode base;

    ASTNode** elements;
    unsigned short elementsCount;

    PipelineUnit* units;
    unsigned short unitCount;

    TokenType* pipeTypes;
    StateType* operations;
    StateType* directions;
} AssignmentNode;

typedef struct {
    size_t position;
    size_t currentLine;
    size_t currentColumn;

    Vector* directives;

    char currentChar;

    Token currentToken;
    Token previousToken;

    Token* tokenArray;
    int current;

    NodePages* nodePages;

    char* filename;
    int fileSize;
    const char* file;

    // TODO: create a "Buffer" struct type to organize the buffers

    // Used for things like Lists, Pipelines, etc...
    Vector* elementBuffer;

    // Used for Pipelines
    Vector* directionBuffer;
    Vector* pipeTypeBuffer;
    Vector* pipeUnitBuffer;
    Vector* opBuffer;

    ProgramNode* AST;

    int depth;

    bool hadError;
} ParserState;

// TODO: finish

typedef struct SemaState SemaState;
typedef struct GlobalScope GlobalScope;

typedef struct {
    char* filename;
    char* file;
    size_t fileSize;
    int fd;

    ParserState* parser;
} File;

typedef enum {
    ERROR_UNTERMINATED,
    ERROR_UNKNOWN_CHARACTER,
    ERROR_EXPECTED,
    ERROR_EMPTY,
    ERROR_SYNTAX

} ErrorType;

typedef enum {
    INFO,
    WARNING,
    ERROR
} ErrorClass;

typedef struct {
    ErrorType errorType;
    int info;

    ErrorClass errorClass;

    char* context;
    char* filename;
    const char* file;
    int fileSize;

    TokenLocation location;
} Error;

typedef struct {
    Error* errorArray;

    int errorCapacity;
    int errorCount;
} ErrorState;

extern ErrorState* errors;
extern atomic_bool criticalFailure;

void* allocate(int amount, int size);
void* reallocate(void* ptr, size_t size);
void* freeAllocation(void* ptr);

Vector* vector(size_t elementSize, unsigned int initialCapacity);
void* push(Vector* vec, void* val);

void setupKeywords();
int lex(File *file);

ParserState* initParser(char* filename, int fileSize, const char* file);
int parse(File *file);
void showAST(ParserState* parser, ASTNode* node, int depth);

void throwError(char* filename, int fileSize, const char* file, TokenLocation location, ErrorType errorCode, int info, ErrorClass errorClass, ...);

void macro(ParserState* parser, Token* input, int inputCount, Token* target, int targetCount, int start);

const char* fetchTokenTypeString(TokenType type);
const char* fetchTokenStateString(StateType type);

Token previous(ParserState* parser);
Token current(ParserState* parser);
Token next(ParserState* parser);
Token consume(TokenType type, StateType state, ParserState* lexer);
void synchronize(ParserState* lexer);
Token tokenPeek(unsigned int n, ParserState* lexer);
Token scanToken(ParserState* lexer);

int internString(char* str, int length);

static inline void extractTokenText(char* file, Token token, char* buffer, size_t bufferSize) {
    if (token.type == TOKEN_EOF) {
        strncpy(buffer, "EOF", bufferSize); 
        return;
    }

    size_t copyLength = token.pos.length < (bufferSize - 1) ? token.pos.length : (bufferSize - 1);

    memcpy(buffer, file + token.pos.loc, copyLength);
    buffer[copyLength] = '\0';
}

static Directive* createDirective(StateType directiveType, TokenLocation location, size_t size, Directive* directives) {
    Directive dir = {
        .directiveType = directiveType,
        .loc = location,
    };

    Directive* directive = allocate(1, size);

    memcpy(directive, &dir, sizeof(Directive));

    return directive;
}

bool isAtEnd(Token currentToken);
bool checkType(TokenType type, Token currentToken);
bool checkState(StateType state, ParserState* parser);
bool checkToken(TokenType type, StateType state, ParserState* parser);

#endif