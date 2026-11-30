#include "share.h"
#include <assert.h>

#define NODE_PAGE_SIZE 4096
#define BUFFER_SIZE 2048

NodePage* createNodePage(){
    NodePage* nodes = allocate(1, sizeof(NodePage));

    nodes->nodesArray = allocate(1, NODE_PAGE_SIZE);
    nodes->capacity = NODE_PAGE_SIZE;
    nodes->offset = 0;
    nodes->next = NULL;

    return nodes;
}

void* allocNode(NodePages* nodePages, size_t size) {
    NodePage* nodes = nodePages->currentPage;
    size = (size + 7) & ~7;

    if (size > NODE_PAGE_SIZE) {
        fprintf(stderr, "ERROR: AST node too large.\n");
        criticalFailure = true;
    }

    if((nodes->offset + size) >= nodes->capacity) {
        nodePages->currentPage = createNodePage();
        nodes->next = nodePages->currentPage;
        nodes = nodePages->currentPage;
    }

    void* ptr = &nodes->nodesArray[nodes->offset];
    nodes->offset += size;

    return ptr;
}

ParserState* initParser(char* filename, int fileSize, const char* file) {
    ParserState* initParse = allocate(1, sizeof(ParserState));

    initParse->fileSize = fileSize;
    initParse->file = file;
    initParse->filename = filename;

    // lexer ...
    initParse->position = 0;
    initParse->currentLine = 1;
    initParse->currentColumn = 1;
    initParse->currentChar = fileSize > 0 ? file[fileSize - 1] : '\0';

    initParse->currentToken = (Token){0};
    initParse->previousToken = (Token){0};
    //       ...

    initParse->current = 0;
    initParse->nodePages = allocate(1, sizeof(NodePages));
    initParse->nodePages->firstPage = createNodePage();
    initParse->nodePages->currentPage = initParse->nodePages->firstPage;

    initParse->elementBuffer = vector(sizeof(ASTNode**), BUFFER_SIZE);
    initParse->directionBuffer = vector(sizeof(StateType), BUFFER_SIZE);
    initParse->pipeTypeBuffer = vector(sizeof(TokenType), BUFFER_SIZE);
    initParse->pipeUnitBuffer = vector(sizeof(PipelineUnit), BUFFER_SIZE);
    initParse->opBuffer = vector(sizeof(StateType), BUFFER_SIZE);
    initParse->directives = vector(sizeof(Directive), 32);

    initParse->AST = allocNode(initParse->nodePages, sizeof(ProgramNode));
    initParse->AST->base.type = AST_PROGRAM;
    ((ProgramNode*)initParse->AST)->statementCount = 0;

    initParse->hadError = false;

    scanToken(initParse);

    return initParse;
}

inline bool isAtEnd(Token currentToken) {
    return (currentToken.type == TOKEN_EOF);
}

// Check functions check if the type matches, and match functions do that, and then advance

inline bool checkType(TokenType type, Token currentToken) {
    if (isAtEnd(currentToken)) return false;
    return currentToken.type == type;
}

inline bool matchType(TokenType type, ParserState* parser) {
    if (checkType(type, current(parser))) {
        scanToken(parser);
        return true;
    }
    
    return false;
}

inline bool checkState(StateType state, ParserState* parser) {
    if (isAtEnd(current(parser))) return false;
    return current(parser).state == state;
}

inline bool matchState(StateType state, ParserState* parser) {
    if (checkState(state, parser)) {
        scanToken(parser);
        return true;
    }
    
    return false;
}

inline bool matchToken(TokenType type, StateType state, Token currentToken, ParserState* parser) {
    if (checkState(state, parser) && checkType(type, current(parser))) {
        scanToken(parser);
        return true;
    }
    
    return false;
}

inline bool checkToken(TokenType type, StateType state, ParserState* parser) {
    return checkState(state, parser) && checkType(type, current(parser));
}

#define TYPE_MASK ((1ULL << TYPE_INT) | (1ULL << TYPE_CHAR) | (1ULL << TYPE_FLOAT) | (1ULL << TYPE_DOUBLE) | (1ULL << TYPE_BOOL))
#define ROOT_IDENTIFIER_MASK ((1ULL << IDENTIFIER_OBJ) | (1ULL << IDENTIFIER_NAMESPACE) | (1ULL << IDENTIFIER_STRUCT) | (1ULL << IDENTIFIER_ENUM))
#define PIPELINE_MASK ((1ULL << TOKEN_PIPE) | (1ULL << TOKEN_ASSIGN_PIPE) | (1ULL << TOKEN_ASSIGN_OP_LEFT) | (1ULL << TOKEN_ASSIGN_OP_RIGHT))
#define ASSIGN_OP_MASK ((1ULL << TOKEN_ASSIGN_OP) | (1ULL << TOKEN_ASSIGN_OP_LEFT) | (1ULL << TOKEN_ASSIGN_OP_RIGHT))

void synchronize(ParserState* parser) {
    parser->elementBuffer->count = 0;
    parser->directionBuffer->count = 0;
    parser->pipeTypeBuffer->count = 0;
    parser->opBuffer->count = 0;

    // Always advance past the invalid token first
    scanToken(parser);

    while (!isAtEnd(current(parser))) {
        // If the previous token was a semicolon, we reached the end of a statement
        if (previous(parser).type == TOKEN_SEMICOLON) return;

        Token currentToken = current(parser);

        // Check if current token starts a new statement/declaration
        if (currentToken.type == TOKEN_IDENTIFIER) {
            if (((1ULL << currentToken.state) & (TYPE_MASK | ROOT_IDENTIFIER_MASK)) != 0) {
                return;
            }
        }

        scanToken(parser);
    }
}

typedef enum {
    PREC_NONE,
    PREC_ASSIGNMENT,
    PREC_PIPE,
    PREC_OR,
    PREC_XOR,
    PREC_AND,
    PREC_EQUALITY,
    PREC_COMPARISON,
    PREC_ADDITIVE,
    PREC_MULTIPLICATIVE,
    PREC_UNARY,
    PREC_POSTFIX,
    PREC_PRIMARY
} Precedence;

typedef ASTNode* (*PrefixHandler)(ParserState* parser);
typedef ASTNode* (*InfixHandler)(ASTNode* left, ParserState* parser);

typedef struct {
    PrefixHandler prefix;
    InfixHandler infix;
    Precedence rank;
} ParseRule;

ASTNode* parseLiteral(ParserState* parser);
ASTNode* parseIdentifier(ParserState* parser);
ASTNode* parseKeyword(ParserState* parser);
ASTNode* parsePrefixUnary(ParserState* parser);
ASTNode* parsePostfixUnary(ASTNode* left, ParserState* parser);
ASTNode* parseBinary(ASTNode* left, ParserState* parser);
ASTNode* parsePipe(ASTNode* left, ParserState* parser);
ASTNode* parseAssignmentPipe(ASTNode* left, ParserState* parser);
ASTNode* parseBucket(ParserState* parser) ;
ASTNode* parseGrouping(ParserState* parser);
ASTNode* parseList(ParserState* parser);
ASTNode* parseIndex(ASTNode* left, ParserState* parser);
ASTNode* parseProc(ParserState* parser);
ASTNode* parseCast(ParserState* parser);
ASTNode* parseMemberAccess(ASTNode* left, ParserState* parser);
ASTNode* parseCompileTime(ParserState* parser);
ASTNode* parseSpecial(ParserState* parser);

ParseRule fetchRule(Token token) {
    ParseRule rule = {NULL, NULL, PREC_NONE};

    switch (token.type) {
        case TOKEN_LITERAL:
            rule.prefix = parseLiteral;
            rule.rank = PREC_NONE;
            break;
            
        case TOKEN_BUCKET:
            rule.prefix = parseBucket;
            rule.rank = PREC_PRIMARY;
            break;

        case TOKEN_IDENTIFIER:
            if(((1ULL << token.state) & (ROOT_IDENTIFIER_MASK | TYPE_MASK)) == 0) {
                rule.prefix = parseIdentifier;
            } else {
                rule.prefix = parseKeyword;
            }
            rule.rank = PREC_NONE;
            break;

        case TOKEN_PIPE:
            rule.infix = parsePipe;
            rule.rank = PREC_PIPE;
            break;

        case TOKEN_ASSIGN_PIPE:
        case TOKEN_ASSIGN_OP:
        case TOKEN_ASSIGN_OP_LEFT:
        case TOKEN_ASSIGN_OP_RIGHT:
            rule.infix = parseAssignmentPipe;
            rule.rank = PREC_ASSIGNMENT;
            break;

        case TOKEN_PAREN:
            if(token.state == LEFT) {
                rule.prefix = parseGrouping;
            }
            break;
        
        case TOKEN_BRACKET:
            if(token.state == LEFT) {
                rule.prefix = parseList;
                rule.infix = parseIndex;
                rule.rank = PREC_PRIMARY;
            }
            break;
        case TOKEN_BRACE:
            if(token.state == LEFT) {
                rule.prefix = parseProc;
            }
            break;
        case TOKEN_ANGLE:
            if(token.state == LEFT) {
                rule.prefix = parseCast;
                rule.infix = parseBinary;
                rule.rank = PREC_PRIMARY;
            } 
            break;
        case TOKEN_DOT:
        case TOKEN_SCOPE_RESOLVE:
            rule.infix = parseMemberAccess;
            rule.rank = PREC_PRIMARY;
            break;
        case TOKEN_OCTOTHROPE:
            rule.prefix = parseCompileTime;
            rule.rank = PREC_PRIMARY;
            break;
        case TOKEN_DOLLAR:
            rule.prefix = parsePrefixUnary;
            break;
    }

    switch(token.state) {
        case IDENTIFIER_NOT:
            rule.prefix = parsePrefixUnary;
            rule.rank = PREC_UNARY;
            break;
        case IDENTIFIER_AND:
            rule.infix = parseBinary;
            rule.rank = PREC_AND;
            break;
        case IDENTIFIER_OR:
            rule.infix = parseBinary;
            rule.rank = PREC_OR;
            break;
        case IDENTIFIER_XOR:
            rule.infix = parseBinary;
            rule.rank = PREC_XOR;
            break;
        case OP_PLUS:
            rule.infix = parseBinary;
            rule.rank = PREC_ADDITIVE;
            break;
        case OP_MINUS:
            rule.prefix = parsePrefixUnary;
            rule.infix = parseBinary;
            rule.rank = PREC_ADDITIVE;
            break;
        case OP_MULTIPLICATION:
        case OP_DIVISION:
        case OP_MODULO:
            rule.infix = parseBinary;
            rule.rank = PREC_MULTIPLICATIVE;
            break;
        case OP_INCREMENT:
            rule.prefix = parsePrefixUnary;
            rule.infix = parsePostfixUnary;
            rule.rank = PREC_POSTFIX;
            break;
        case OP_DECREMENT:
            rule.prefix = parsePrefixUnary;
            rule.infix = parsePostfixUnary;
            rule.rank = PREC_POSTFIX;
            break;
        case IDENTIFIER_EVAL:
            rule.infix = parsePostfixUnary;
            rule.rank = PREC_POSTFIX;
            break;
    }

    return rule;
}

ASTNode* parsePrecedence(Precedence rank, ParserState* parser) {
    parser->depth++;

    ParseRule rule = fetchRule(current(parser));
    if (rule.prefix == NULL) {
        Token errorToken = current(parser);

        char receivedWord[128];
        extractTokenText(parser->file, errorToken, receivedWord, sizeof(receivedWord));

        throwError(parser->filename, parser->fileSize, parser->file, errorToken.pos, ERROR_EXPECTED, TOKEN_UNKNOWN + 1, ERROR, "expression", receivedWord);
        synchronize(parser);

        parser->depth--;
        return NULL; 
    }

    scanToken(parser);
    ASTNode* left = rule.prefix(parser);
    ParseRule nextRule = fetchRule(current(parser));
    while(rank < nextRule.rank){
        scanToken(parser);
        nextRule = fetchRule(previous(parser));
        left = nextRule.infix(left, parser);
        nextRule = fetchRule(current(parser));
    }

    parser->depth--;
    return left;
}

ASTNode* parseLiteral(ParserState* parser) {
    LiteralNode* node = allocNode(parser->nodePages, sizeof(LiteralNode));

    node->base.mainToken = previous(parser);
    switch(node->base.mainToken.state) {
        case LITERAL_CHAR:
            node->base.type = AST_CHAR;
            break;
        case LITERAL_STRING:
            node->base.type = AST_STRING;
            break;
        case LITERAL_NUMBER:
            node->base.type = AST_NUMBER;
            break;
    }

    return (ASTNode*)node;
}

ASTNode* parseIdentifier(ParserState* parser) {
    IdentifierNode* node = allocNode(parser->nodePages, sizeof(IdentifierNode));

    node->base.mainToken = previous(parser);
    node->base.type = AST_IDENTIFIER;

    return (ASTNode*)node;
}

ASTNode* parseKeyword(ParserState* parser) {
    KeywordNode* node = allocNode(parser->nodePages, sizeof(KeywordNode));

    node->base.mainToken = previous(parser);
    node->base.type = AST_KEYWORD;

    node->name = parsePrecedence(PREC_PIPE, parser);

    return (ASTNode*)node;
}

ASTNode* parseGrouping(ParserState* parser) {
    ASTNode* innerNode = parsePrecedence(PREC_NONE, parser);
    consume(TOKEN_PAREN, RIGHT, parser);

    return innerNode;
}

ASTNode* parseAssignmentPipe(ASTNode* left, ParserState* parser) {
    AssignmentNode* node = allocNode(parser->nodePages, sizeof(AssignmentNode));
    node->base.type = AST_ASSIGNMENT;
    node->base.mainToken = previous(parser);

    int elemIdx = parser->elementBuffer->count;
    int dirIdx = parser->directionBuffer->count;
    int pipeTypeIdx = parser->pipeTypeBuffer->count;
    int opIdx = parser->opBuffer->count;
    int unitIdx = parser->pipeUnitBuffer->count;

    StateType activeDirection = NONE;
    int unitStart = 0;

    push(parser->elementBuffer, &left);

    while (true) {
        TokenType currentPipe = previous(parser).type; // TODO: remember to account for this when doing on demand lexer
        StateType currentState = previous(parser).state;

        StateType currentDir = (currentPipe == TOKEN_ASSIGN_OP) ? NONE : ((currentPipe == TOKEN_ASSIGN_PIPE) ? (currentState) : ((currentPipe == TOKEN_ASSIGN_OP_LEFT) ? LEFT : RIGHT));

        if(currentPipe == TOKEN_ASSIGN_PIPE) {
            push(parser->directionBuffer, &(StateType){currentState});
            push(parser->opBuffer, &(StateType){NONE});
        } else {
            push(parser->directionBuffer, &(StateType){currentDir});
            push(parser->opBuffer, &(StateType){currentState});
        }

        push(parser->pipeTypeBuffer, &(TokenType){currentPipe});
        push(parser->elementBuffer, &(ASTNode*){parsePrecedence(PREC_ASSIGNMENT, parser)});

        if(activeDirection != NONE && currentDir != NONE && activeDirection != currentDir) {
            PipelineUnit unit = {
                .start = unitStart,
                .end = (parser->elementBuffer->count - elemIdx) - 1,
                .direction = activeDirection,
            };

            push(parser->pipeUnitBuffer, &unit);

            unitStart = unit.end;
            activeDirection = currentDir;
        } else if (activeDirection == NONE) activeDirection = currentDir;


        if ((((1ULL << current(parser).type) & PIPELINE_MASK) != 0) && !checkType(TOKEN_EOF, current(parser))) {
            scanToken(parser);
        } else {
            break;
        }
    }

    PipelineUnit finalUnit = {
        .start = unitStart,
        .end = (parser->elementBuffer->count - elemIdx) - 1,
        .direction = activeDirection,
    };
    push(parser->pipeUnitBuffer, &finalUnit);

    node->elements = allocate((parser->elementBuffer->count - elemIdx), sizeof(ASTNode*));
    memcpy(node->elements, &((ASTNode**)parser->elementBuffer->data)[elemIdx], (parser->elementBuffer->count - elemIdx) * sizeof(ASTNode*));

    node->directions = allocate((parser->directionBuffer->count - dirIdx), sizeof(StateType));
    memcpy(node->directions, &((StateType*)parser->directionBuffer->data)[dirIdx], (parser->directionBuffer->count - dirIdx) * sizeof(StateType));

    node->pipeTypes = allocate((parser->pipeTypeBuffer->count - pipeTypeIdx), sizeof(TokenType));
    memcpy(node->pipeTypes, &((TokenType*)parser->pipeTypeBuffer->data)[pipeTypeIdx], (parser->pipeTypeBuffer->count - pipeTypeIdx) * sizeof(TokenType));

    node->operations = allocate((parser->opBuffer->count - opIdx), sizeof(StateType));
    memcpy(node->operations, &((StateType*)parser->opBuffer->data)[opIdx], (parser->opBuffer->count - opIdx) * sizeof(StateType));

    node->units = allocate((parser->pipeUnitBuffer->count - unitIdx), sizeof(PipelineUnit));
    memcpy(node->units, &((PipelineUnit*)parser->pipeUnitBuffer->data)[unitIdx], (parser->pipeUnitBuffer->count - unitIdx) * sizeof(PipelineUnit));

    node->elementsCount = parser->elementBuffer->count - elemIdx;
    node->unitCount = parser->pipeUnitBuffer->count - unitIdx;

    parser->elementBuffer->count = elemIdx;
    parser->directionBuffer->count = dirIdx;
    parser->pipeTypeBuffer->count = pipeTypeIdx;
    parser->opBuffer->count = opIdx;
    parser->pipeUnitBuffer->count = unitIdx;
    
    return (ASTNode*)node;
}

ASTNode* parsePipe(ASTNode* left, ParserState* parser) {
    PipelineNode* node = allocNode(parser->nodePages, sizeof(PipelineNode));
    node->base.type = AST_PIPE;
    node->base.mainToken = previous(parser);
    
    int elemIdx = parser->elementBuffer->count;
    int dirIdx = parser->directionBuffer->count;
    int pipeTypeIdx = parser->pipeTypeBuffer->count;
    int opIdx = parser->opBuffer->count;
    int unitIdx = parser->pipeUnitBuffer->count;

    StateType activeDirection = NONE;
    int unitStart = 0;

    push(parser->elementBuffer, &left);

    while (true) {
        TokenType currentPipe = previous(parser).type;
        StateType currentDirection = previous(parser).state;

        push(parser->directionBuffer, &(StateType){currentDirection});
        push(parser->pipeTypeBuffer, &(TokenType){currentPipe});
        push(parser->opBuffer, &(StateType){NONE});

        if (activeDirection == NONE) {
            activeDirection = currentDirection;
        } else if(activeDirection != NONE && currentDirection != NONE && activeDirection != currentDirection) {
            PipelineUnit unit = {
                .start = unitStart,
                .end = (parser->elementBuffer->count - elemIdx) - 1,
                .direction = activeDirection,
            };

            push(parser->pipeUnitBuffer, &unit);

            unitStart = unit.end;
            activeDirection = currentDirection;
        }

        push(parser->elementBuffer, &(ASTNode*){parsePrecedence(PREC_PIPE, parser)});

        if ((((1ULL << current(parser).type) & PIPELINE_MASK) != 0) && !checkType(TOKEN_EOF, current(parser))) {
            scanToken(parser);
        } else {
            break;
        }
    }

    PipelineUnit finalUnit = {
        .start = unitStart,
        .end = (parser->elementBuffer->count - elemIdx) - 1,
        .direction = activeDirection,
    };

    push(parser->pipeUnitBuffer, &finalUnit);

    node->elements = allocate((parser->elementBuffer->count - elemIdx), sizeof(ASTNode*));
    memcpy(node->elements, &((ASTNode**)parser->elementBuffer->data)[elemIdx], (parser->elementBuffer->count - elemIdx) * sizeof(ASTNode*));

    node->directions = allocate((parser->directionBuffer->count - dirIdx), sizeof(StateType));
    memcpy(node->directions, &((StateType*)parser->directionBuffer->data)[dirIdx], (parser->directionBuffer->count - dirIdx) * sizeof(StateType));

    node->units = allocate((parser->pipeUnitBuffer->count - unitIdx), sizeof(PipelineUnit));
    memcpy(node->units, &((PipelineUnit*)parser->pipeUnitBuffer->data)[unitIdx], (parser->pipeUnitBuffer->count - unitIdx) * sizeof(PipelineUnit));

    node->elementsCount = parser->elementBuffer->count - elemIdx;
    node->unitCount = parser->pipeUnitBuffer->count - unitIdx;

    parser->elementBuffer->count = elemIdx;
    parser->directionBuffer->count = dirIdx;
    parser->pipeTypeBuffer->count = pipeTypeIdx;
    parser->opBuffer->count = opIdx;
    parser->pipeUnitBuffer->count = unitIdx;

    return (ASTNode*)node;
}

ASTNode* parsePrefixUnary (ParserState* parser) {
    UnaryOpNode* node = allocNode(parser->nodePages, sizeof(UnaryOpNode));
    
    node->base.mainToken = previous(parser);
    node->base.type = AST_UNARY_OP;
    node->operand = parsePrecedence(PREC_UNARY, parser);
    node->isPostfix = false;

    return (ASTNode*)node;
}

ASTNode* parsePostfixUnary(ASTNode* left, ParserState* parser) {
    UnaryOpNode* node = allocNode(parser->nodePages, sizeof(UnaryOpNode));

    node->base.mainToken = previous(parser);
    node->base.type = AST_UNARY_OP;
    node->operand = left;
    node->isPostfix = true;

    return (ASTNode*)node;
}

ASTNode* parseBinary (ASTNode* left, ParserState* parser) {
    BinaryOpNode* node = allocNode(parser->nodePages, sizeof(BinaryOpNode));

    ParseRule rule = fetchRule(previous(parser));

    node->base.mainToken = previous(parser);
    node->base.type = AST_BINARY_OP;
    node->left = left;
    node->right = parsePrecedence(rule.rank + 1, parser);

    return (ASTNode*)node;
}

ASTNode* parseIndex(ASTNode* left, ParserState* parser) {
    IndexNode* node = allocNode(parser->nodePages, sizeof(IndexNode));

    node->base.mainToken = previous(parser);
    node->base.type = AST_INDEX;
    node->left = left;
    node->index = parsePrecedence(PREC_NONE, parser);

    consume(TOKEN_BRACKET, RIGHT, parser);

    return (ASTNode*)node;
}

ASTNode* parseMemberAccess(ASTNode* left, ParserState* parser) {
    MemberAccessNode* node = allocNode(parser->nodePages, sizeof(MemberAccessNode));

    node->base.mainToken = previous(parser);
    switch (node->base.mainToken.type) {
        case TOKEN_DOT:
            node->base.type = AST_MEMBER_ACCESS;
            break;
        case TOKEN_SCOPE_RESOLVE:
            node->base.type = AST_SCOPE_RESOLVE;
            break;
    }

    node->left = left;
    node->property = consume(TOKEN_IDENTIFIER, -1, parser);

    return (ASTNode*)node;
}

ASTNode* parseList (ParserState* parser) {
    int listIdx = parser->elementBuffer->count;
    ListNode* node = allocNode(parser->nodePages, sizeof(ListNode));
    node->base.type = AST_LIST;

    node->base.mainToken = previous(parser);

    if (checkToken(TOKEN_BRACKET, RIGHT, parser)) {
        node->elementCount = 0;
        scanToken(parser);
    } else {
        do {
            push(parser->elementBuffer, &(ASTNode*){parsePrecedence(PREC_NONE, parser)});
        } while (matchType(TOKEN_COMMA, parser) &&
                !checkToken(TOKEN_BRACKET, RIGHT, parser) &&
                !checkType(TOKEN_EOF, current(parser)));

        consume(TOKEN_BRACKET, RIGHT, parser);

        node->elements = allocate((parser->elementBuffer->count - listIdx), sizeof(ASTNode*));
        memcpy(node->elements, &((ASTNode**)parser->elementBuffer->data)[listIdx], (parser->elementBuffer->count - listIdx) * sizeof(ASTNode*));

        node->elementCount = parser->elementBuffer->count - listIdx;
        parser->elementBuffer->count= listIdx;

    }

    return (ASTNode*)node;
}

ASTNode* parseCast (ParserState* parser) {
    CastNode* node = allocNode(parser->nodePages, sizeof(CastNode));
    node->base.type = AST_CAST;
    node->base.mainToken = previous(parser);

    if (checkToken(TOKEN_ANGLE, RIGHT, parser)) {
        node->cast = (Token){0};
        node->target = NULL;

        Token errorToken = current(parser);

        char receivedWord[128];
        extractTokenText(parser->file, errorToken, receivedWord, sizeof(receivedWord));
        
        throwError(parser->filename, parser->fileSize, parser->file, errorToken.pos, ERROR_EMPTY, 1,ERROR, "cast", receivedWord);
        synchronize(parser);
    } else {
        node->cast = consume(TOKEN_IDENTIFIER, -1, parser);

        consume(TOKEN_ANGLE, RIGHT, parser);

        node->target = parsePrecedence(PREC_UNARY, parser);
    }

    return (ASTNode*)node;
}

ASTNode* parseBucket(ParserState* parser) {
    int bucketIdx = parser->elementBuffer->count;
    BucketNode* node = allocNode(parser->nodePages, sizeof(BucketNode));
    node->base.type = AST_BUCKET;
    node->base.mainToken = previous(parser);

    node->minimumBucketCount = 0;
    node->maximumBucketCount = 0;

    if (checkType(TOKEN_BUCKET, current(parser))) {
        node->buckets = NULL;

        Token errorToken = current(parser);
        
        char receivedWord[128];
        extractTokenText(parser->file, errorToken, receivedWord, sizeof(receivedWord));

        throwError(parser->filename, parser->fileSize, parser->file, errorToken.pos, ERROR_EXPECTED, TOKEN_UNKNOWN + 1, ERROR, "expression", receivedWord);
        synchronize(parser);
        return NULL;
    }

    do {
        push(parser->elementBuffer, &(ASTNode*){parsePrecedence(PREC_NONE, parser)});

        switch(current(parser).type) {
            case TOKEN_QMARK:
                matchType(TOKEN_QMARK, parser);
                node->maximumBucketCount++;
                break;
            case TOKEN_ELLIPSIS:
                matchType(TOKEN_ELLIPSIS, parser);
                node->maximumBucketCount = -1;
                break;
            default:
                node->minimumBucketCount++;
                node->maximumBucketCount++;
        }
    } while (matchType(TOKEN_COMMA, parser) &&
             !checkToken(TOKEN_BUCKET, NONE, parser) &&
             !checkType(TOKEN_EOF, current(parser)));

    consume(TOKEN_BUCKET, -1, parser);

    node->buckets = allocate((parser->elementBuffer->count - bucketIdx), sizeof(ASTNode*));
    memcpy(node->buckets, &((ASTNode**)parser->elementBuffer->data)[bucketIdx], (parser->elementBuffer->count - bucketIdx) * sizeof(ASTNode*));

    parser->elementBuffer->count = bucketIdx;

    ASTNode* targetExpression = parsePrecedence(PREC_PIPE, parser);
    targetExpression->buckets = node;

    return targetExpression;
}

ASTNode* parseProc(ParserState* parser) {
    int procIdx = parser->elementBuffer->count;
    ProcNode* node = allocNode(parser->nodePages, sizeof(ProcNode));
    node->base.type = AST_PROC;
    node->base.mainToken = previous(parser);

    if (checkToken(TOKEN_BRACE, RIGHT, parser)) {
        node->statementCount = 0;
        node->statements = NULL;
        scanToken(parser);
    } else {
        do {
            push(parser->elementBuffer, &(ASTNode*){parsePrecedence(PREC_NONE, parser)});

            consume(TOKEN_SEMICOLON, -1, parser);
        } while(!checkToken(TOKEN_BRACE, RIGHT, parser) &&
            !checkType(TOKEN_EOF, current(parser)));
    
        consume(TOKEN_BRACE, RIGHT, parser);

        node->statements = allocate((parser->elementBuffer->count - procIdx), sizeof(ASTNode*));
        memcpy(node->statements, &((ASTNode**)parser->elementBuffer->data)[procIdx], (parser->elementBuffer->count - procIdx) * sizeof(ASTNode*));

        node->statementCount = parser->elementBuffer->count - procIdx;
        parser->elementBuffer->count = procIdx;
    }

    return (ASTNode*)node;
}

ASTNode* parseCompileTime(ParserState* parser) {
    Token directive = consume(TOKEN_IDENTIFIER, -1, parser);
        switch(directive.state) {
        }

    return NULL;
}

void printIndent(int depth) {
    for(int i = 0; i < depth; i++) {
        printf("  ");
    }
}

void showAST(ParserState* parser, ASTNode* node, int depth) {
    if (node == NULL) return;

    printIndent(depth);

    if (node->type != AST_PROGRAM) {
        printf("[Line %d, Col %d] ", node->mainToken.pos.line, node->mainToken.pos.column);
    }

    switch (node->type) {
        case AST_IDENTIFIER:
        case AST_KEYWORD:
        case AST_SPECIAL_IDENTIFIER: {
            char buffer[64];
            extractTokenText(parser->file, node->mainToken, buffer, 64);
            printf("\033[0mIDENTIFIER (%s): %s\n", ((IdentifierNode*)node)->base.mainToken.type == TOKEN_IDENTIFIER ? "REGULAR" : (node->type == AST_SPECIAL_IDENTIFIER ? "SPECIAL" : "KEYWORD"), buffer);
            break;
        }

        case AST_CHAR:
        case AST_STRING:
        case AST_NUMBER: {
            char buffer[64];
            extractTokenText(parser->file, node->mainToken, buffer, 64);
            printf("\033[0mLITERAL (%s): %s\n", fetchTokenStateString(node->mainToken.state), buffer);
            break;
        }

        case AST_BINARY_OP:
            printf("\033[0mBINARY_OP:\n");
            printIndent(depth + 1);
            printf("Left:\n");
            showAST(parser, ((BinaryOpNode*)node)->left, depth + 2);
            printIndent(depth + 1);
            printf("Right:\n");
            showAST(parser, ((BinaryOpNode*)node)->right, depth + 2);
            break;
        
        case AST_UNARY_OP:
            printf("\033[0mUNARY_OP:\n");
            printIndent(depth + 1);
            printf("Operand: \n");
            showAST(parser, ((UnaryOpNode*)node)->operand, depth + 2);
            printIndent(depth + 1);
            printf("Operator");
            if(((UnaryOpNode*)node)->isPostfix == true) {
                printf(" (postfix):");
            } else {
                printf(" (prefix):");
            }
            printf("\n");
            printIndent(depth + 2);
            printf("%s\n", fetchTokenStateString(((UnaryOpNode*)node)->base.mainToken.state));
            break;

        case AST_PIPE:
            printf("PIPELINE:\n");
            printIndent(depth + 1);
            printf("Elements (%d):\n", ((PipelineNode*)node)->elementsCount);

            for(int i = 0; i < ((PipelineNode*)node)->elementsCount; i++) {
                showAST(parser, ((PipelineNode*)node)->elements[i], depth + 2);
            }

            printIndent(depth + 1);
            printf("Units (%d):\n", ((PipelineNode*)node)->unitCount);

            for(int i = 0; i < ((PipelineNode*)node)->unitCount; i++) {
                printIndent(depth + 2);
                printf("[%d] Direction: %s\n", i, fetchTokenStateString(((PipelineNode*)node)->units[i].direction));
                printIndent(depth + 2);
                printf("[%d] Start: %d\n", i, ((PipelineNode*)node)->units[i].start);
                printIndent(depth + 2);
                printf("[%d] End: %d\n", i, ((PipelineNode*)node)->units[i].end);
            }
            break;

        case AST_ASSIGNMENT:
            printf("ASSIGNMENT_PIPELINE:\n");
            printIndent(depth + 1);
            printf("Elements (%d):\n", ((AssignmentNode*)node)->elementsCount);

            for(int i = 0; i < ((AssignmentNode*)node)->elementsCount; i++) {
                showAST(parser, ((AssignmentNode*)node)->elements[i], depth + 2);

                if (i < ((AssignmentNode*)node)->elementsCount - 1) {
                    printIndent(depth + 2);
                    printf("pipeType: %s\n", fetchTokenTypeString(((AssignmentNode*)node)->pipeTypes[i]));
                    if (((1ULL << ((AssignmentNode*)node)->pipeTypes[i]) & (ASSIGN_OP_MASK)) != 0) {
                        printIndent(depth + 2);
                        printf("Operation: %s\n", fetchTokenStateString(((AssignmentNode*)node)->operations[i]));
                    }
                }
            }

            printIndent(depth + 1);
            printf("Units (%d):\n", ((AssignmentNode*)node)->unitCount);

            for(int i = 0; i < ((AssignmentNode*)node)->unitCount; i++) {
                printIndent(depth + 2);
                printf("Direction: %s\n", fetchTokenStateString(((AssignmentNode*)node)->units[i].direction));

                printIndent(depth + 2);
                printf("Start: %d\n", ((AssignmentNode*)node)->units[i].start);

                printIndent(depth + 2);
                printf("End: %d\n", ((AssignmentNode*)node)->units[i].end);
            }
            break;

        case AST_PROC:
            printf("CODEBLOCK:\n");
            printIndent(depth + 1);
            printf("Statements (%d):\n", ((ProcNode*)node)->statementCount);
            for(int i = 0; i < ((ProcNode*)node)->statementCount; i++) {
                showAST(parser, ((ProcNode*)node)->statements[i], depth + 2);
            }
            break;

        case AST_LIST:
            printf("LIST:\n");
            printIndent(depth + 1);
            printf("Elements (%d):\n", ((ListNode*)node)->elementCount);
            for(int i = 0; i < ((ListNode*)node)->elementCount; i++) {
                showAST(parser, ((ListNode*)node)->elements[i], depth + 2);
            }
            break;

        case AST_MEMBER_ACCESS:
        case AST_SCOPE_RESOLVE: {
            printf("%s:\n", node->type == AST_MEMBER_ACCESS ? "MEMBER ACCESS" : "SCOPE RESOLUTION");
            printIndent(depth + 1);
            printf("Target:\n");
            showAST(parser, ((MemberAccessNode*)node)->left, depth + 2);
            char buffer[64];
            extractTokenText(parser->file, ((MemberAccessNode*)node)->property, buffer, 64);
            printIndent(depth + 1);
            printf("Member: %s\n", buffer);
            break;
        }

        case AST_INDEX:
            printf("INDEX:\n");
            printIndent(depth + 1);
            printf("Target:\n");
            showAST(parser, ((IndexNode*)node)->left, depth + 2);
            printIndent(depth + 1);
            printf("Member:\n");
            showAST(parser, ((IndexNode *)node)->index, depth + 2);
            break;

        case AST_CAST:
            printf("CAST:\n");
            printIndent(depth + 1);
            printf("Type: %s\n", fetchTokenStateString(((CastNode*)node)->cast.state));
            printIndent(depth + 1);
            printf("Target:\n");
            showAST(parser, ((CastNode*)node)->target, depth + 2);
            break;

        case AST_BUCKET:
            printf("BUCKET:\n");
            // Add any specific prints for buckets here if needed
            printIndent(depth + 1);
            printf("Buckets (%d-%d):\n", ((BucketNode*)node)->minimumBucketCount, ((BucketNode*)node)->maximumBucketCount);

            printIndent(depth + 2);
            printf("Required (%d):\n", ((BucketNode*)node)->minimumBucketCount);

            for(int i = 0; i < ((BucketNode*)node)->minimumBucketCount; i++) {
                showAST(parser, ((BucketNode*)node)->buckets[i], depth + 3);
            }

            printIndent(depth + 2);
            printf("Optional (%d):\n", ((BucketNode*)node)->maximumBucketCount - ((BucketNode*)node)->minimumBucketCount);

            for(int i = ((BucketNode*)node)->minimumBucketCount; i < ((BucketNode*)node)->maximumBucketCount; i++) {
                showAST(parser, ((BucketNode*)node)->buckets[i], depth + 3);
            }
            break;

        case AST_PROGRAM:
            printf("\n\033[1;34mShowing Generated AST:\033[0m\n");

            for(int i = 0; i < ((ProgramNode*)node)->statementCount; i++) {
                showAST(parser, ((ProgramNode*)node)->statements[i], 0);
            }

            printf("\n");
            break;
    }
}

int parse(File *file) {
    file->parser->elementBuffer->count = 0;

    while(!isAtEnd(current(file->parser))){
        ASTNode* node = parsePrecedence(PREC_NONE, file->parser);
        if (node != NULL) push(file->parser->elementBuffer, &node);

        consume(TOKEN_SEMICOLON, -1, file->parser);
    }

    file->parser->AST->statements = file->parser->elementBuffer->data;
    file->parser->AST->statementCount = file->parser->elementBuffer->count;

    return 0;
}
