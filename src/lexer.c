#include <ctype.h>
#include <stdint.h>

#include "share.h"
#include "keywordHash.h"

#define ORIG_TOKEN_CAPACITY 512

// TODO: combine lexer + parser

char charPeek(size_t n, ParserState *lexer) {
    if(lexer->position + n < lexer->fileSize) 
        return lexer->file[lexer->position + n];

    return '\0';
}

bool changePosition(int n, ParserState* lexer) {
    for (int i = 0; i < n; i++) {
        if(lexer->position < lexer->fileSize) {
            if (lexer->currentChar == '\n') {
                lexer->currentLine++;
                lexer->currentColumn = 1;
            } else {
                lexer->currentColumn++;
            }
            lexer->position++;
        } else {
            return false;
        }
    }

    lexer->currentChar = charPeek(0, lexer);

    return true;
}

Token generateToken(TokenType type, StateType state, TokenLocation startPos, ParserState *lexer) {
    lexer->previousToken = lexer->currentToken;

    Token token = {
        .type = type,
        .state = state,
        .pos.loc = startPos.loc,
        .pos.line = startPos.line,
        .pos.column = startPos.column,
        .pos.length = lexer->position - startPos.loc,
    };

    lexer->currentToken = token;
    return token;
}

Token scanToken(ParserState* lexer) {
    continueScan:

    while (isspace((unsigned char)charPeek(0, lexer))) changePosition(1, lexer);

    lexer->currentChar = charPeek(0, lexer);

    TokenLocation startPos = {
        .line = lexer->currentLine,
        .column = lexer->currentColumn,
        .loc = lexer->position,
    };

    StateType opState = NONE;

    if(lexer->position >= lexer->fileSize) return generateToken(TOKEN_EOF, NONE, startPos, lexer);

    switch(lexer->currentChar) {
        case '"': // TODO: escape sequences
            changePosition(1, lexer);
            while (lexer->currentChar != '"') {
                if(lexer->position >= lexer->fileSize) {
                    throwError(lexer->filename, lexer->fileSize, lexer->file, startPos, ERROR_UNTERMINATED, 0, ERROR, "string");
                    return generateToken(TOKEN_LITERAL, LITERAL_STRING, startPos, lexer);
                }
                changePosition(1, lexer);
            }
            changePosition(1, lexer);
            return generateToken(TOKEN_LITERAL, LITERAL_STRING, startPos, lexer);

        case '\'':
            changePosition(1, lexer);
            while (lexer->currentChar != '\'') {
                if(lexer->position >= lexer->fileSize) {
                    throwError(lexer->filename, lexer->fileSize, lexer->file, startPos, ERROR_UNTERMINATED, 2, ERROR, "character literal");
                    return generateToken(TOKEN_LITERAL, LITERAL_CHAR, startPos, lexer);
                }
                changePosition(1, lexer);
            }
            changePosition(1, lexer);
            return generateToken(TOKEN_LITERAL, LITERAL_CHAR, startPos, lexer);

        case '.':
            if(charPeek(1, lexer) == '.' && charPeek(2, lexer) == '.') { 
                changePosition(3, lexer);
                return generateToken(TOKEN_ELLIPSIS, NONE, startPos, lexer); 
            }

            changePosition(1, lexer);
            return generateToken(TOKEN_DOT, NONE, startPos, lexer);

        case ':':
            if(charPeek(1, lexer) == ':') {
                changePosition(2, lexer);
                return generateToken(TOKEN_SCOPE_RESOLVE, NONE, startPos, lexer);
            }

            changePosition(1, lexer);
            return generateToken(TOKEN_COLON, NONE, startPos, lexer);

        case '<':
            if(charPeek(1, lexer) == '-') {
                changePosition(2, lexer);
                return generateToken(TOKEN_PIPE, LEFT, startPos, lexer);
            } 
            
            if (charPeek(1, lexer) == '=') {
                switch (charPeek(2, lexer)) {
                    case '+': opState = OP_PLUS;            break;
                    case '-': opState = OP_MINUS;           break;
                    case '*': opState = OP_MULTIPLICATION;  break;
                    case '/': opState = OP_DIVISION;        break;
                    case '^': opState = OP_EXPONENT;        break;
                    case '%': opState = OP_MODULO;          break;
                }

                if (opState != NONE) {
                    changePosition(3, lexer);
                    return generateToken(TOKEN_ASSIGN_OP_LEFT, opState, startPos, lexer);
                }

                changePosition(2, lexer);
                return generateToken(TOKEN_ASSIGN_PIPE, LEFT, startPos, lexer);
            }

            changePosition(1, lexer);
            return generateToken(TOKEN_ANGLE, LEFT, startPos, lexer);
        
        case '|':
            if(charPeek(1, lexer) == '|') {
                changePosition(2, lexer);
                return generateToken(TOKEN_BUCKET, NONE, startPos, lexer);
            }
            changePosition(1, lexer);
            return generateToken(TOKEN_PIPE, NONE, startPos, lexer);

        case '=': 
            if(charPeek(1, lexer) == '>') {
                changePosition(2, lexer);
                return generateToken(TOKEN_ASSIGN_PIPE, RIGHT, startPos, lexer);
            }

            if(charPeek(1, lexer) == '=') {
                changePosition(2, lexer);
                return generateToken(TOKEN_EQUAL, NONE, startPos, lexer);
            }

            changePosition(1, lexer);
            return generateToken(TOKEN_ASSIGN_PIPE, NONE, startPos, lexer);

        case '+': 
            if(charPeek(1, lexer) == '+') {
                changePosition(2, lexer);
                return generateToken(TOKEN_OP, OP_INCREMENT, startPos, lexer);
            }

            opState = OP_PLUS;
            goto checkAssignments;

        case '-':
            if(charPeek(1, lexer) == '>') {
                changePosition(2, lexer);
                return generateToken(TOKEN_PIPE, RIGHT, startPos, lexer);
            }

            if(charPeek(1, lexer) == '-') {
                changePosition(2, lexer);
                return generateToken(TOKEN_OP, OP_DECREMENT, startPos, lexer);
            }

            opState = OP_MINUS;
            goto checkAssignments;

        case '*':
            opState = OP_MULTIPLICATION;
            goto checkAssignments;

        case '/':
            // Handle Comments
            if(charPeek(1, lexer) == '/') {
                while(lexer->currentChar != '\n') {
                    if (!changePosition(1, lexer)) break;
                }
                goto continueScan;
            } else if (charPeek(1, lexer) == '*') {
                changePosition(2, lexer);
                do {
                    if (lexer->currentChar == '*' && charPeek(1, lexer) == '/') {
                        changePosition(2, lexer);
                        goto continueScan;
                    }
                } while (changePosition(1, lexer));

                startPos.length = 2;

                throwError(lexer->filename, lexer->fileSize, lexer->file, startPos, ERROR_UNTERMINATED, 1, ERROR, "block comment");
                while(lexer->position < lexer->fileSize) changePosition(1, lexer);
                goto continueScan;
            }

            opState = OP_DIVISION;
            goto checkAssignments;

        case '^':
            opState = OP_EXPONENT;
            goto checkAssignments;

        case '%':
            opState = OP_MODULO;
            goto checkAssignments;

        case '#': { // TODO: fix ts bro
            changePosition(1, lexer);
            Token temp = scanToken(lexer);

            switch (temp.state) {
                case IDENTIFIER_PRAGMA: {
                    Pragma* pragma = (Pragma*) createDirective(IDENTIFIER_PRAGMA, startPos, sizeof(Pragma), (Directive*) lexer->directives->data);

                    pragma->args = vector(sizeof(Token), 16);
                    pragma->directive.directiveType = temp.state;
                    pragma->directive.loc = startPos;

                    while (1) {
                        if (next(lexer).type == TOKEN_SEMICOLON) break;

                        temp = scanToken(lexer);
                        if (temp.type == TOKEN_IDENTIFIER || temp.type == TOKEN_LITERAL) {
                            push(pragma->args, &temp);
                        } else {
                            break;
                        }
                    }

                    consume(TOKEN_SEMICOLON, NONE, lexer);

                    push(lexer->directives, &pragma->args->data);
                    break;
                }

                case IDENTIFIER_MACRO: { // TODO: turn this from a token parsing problem to a string parsing one
                    Token input = consume(TOKEN_LITERAL, LITERAL_STRING, lexer);
                    Token target = consume(TOKEN_LITERAL, LITERAL_STRING, lexer);
                    consume(TOKEN_SEMICOLON, NONE, lexer);
                    // unfinished
                    break;
                }

                default: {
                    char receivedWord[128];
                    extractTokenText(lexer->file, temp, receivedWord, sizeof(receivedWord));

                    throwError(lexer->filename, lexer->fileSize, lexer->file, temp.pos,
                            ERROR_EXPECTED, TOKEN_IDENTIFIER, ERROR,
                            "known compile-time directive (lowercase, e.g. macro, pragma)", receivedWord);
                    // TODO: finish
                    synchronize(lexer);
                    break;
                }
            }

            goto continueScan;
        }

        case ';': changePosition(1, lexer); return generateToken(TOKEN_SEMICOLON, NONE, startPos, lexer);
        case ',': changePosition(1, lexer); return generateToken(TOKEN_COMMA, NONE, startPos, lexer);
        case '(': changePosition(1, lexer); return generateToken(TOKEN_PAREN, LEFT, startPos, lexer);
        case ')': changePosition(1, lexer); return generateToken(TOKEN_PAREN, RIGHT, startPos, lexer);
        case '{': changePosition(1, lexer); return generateToken(TOKEN_BRACE, LEFT, startPos, lexer);
        case '}': changePosition(1, lexer); return generateToken(TOKEN_BRACE, RIGHT, startPos, lexer);
        case '[': changePosition(1, lexer); return generateToken(TOKEN_BRACKET, LEFT, startPos, lexer);
        case ']': changePosition(1, lexer); return generateToken(TOKEN_BRACKET, RIGHT, startPos, lexer);
        case '>': changePosition(1, lexer); return generateToken(TOKEN_ANGLE, RIGHT, startPos, lexer);
        case '?': changePosition(1, lexer); return generateToken(TOKEN_QMARK, NONE, startPos, lexer);
        case '&': changePosition(1, lexer); return generateToken(TOKEN_AMPERSAND, NONE, startPos, lexer);
        case '$': changePosition(1, lexer); return generateToken(TOKEN_DOLLAR, NONE, startPos, lexer);

        default:
            if (isalpha((unsigned char)lexer->currentChar) || lexer->currentChar == '_') {
                while(isalnum((unsigned char)lexer->currentChar) || lexer->currentChar == '_') {
                    changePosition(1, lexer);
                }

                const struct keyword *k = in_word_set(&lexer->file[startPos.loc], lexer->position - startPos.loc);

                if(k) return generateToken(TOKEN_IDENTIFIER, k->state, startPos, lexer);

                internString(&lexer->file[startPos.loc], lexer->position - startPos.loc);

                return generateToken(TOKEN_IDENTIFIER, NONE, startPos, lexer);

            } else if (isdigit((unsigned char)lexer->currentChar)) {
                bool seen_dot = false;

                while(lexer->currentChar != '\n') {
                    if (isdigit((unsigned char)lexer->currentChar)) {
                        changePosition(1, lexer);
                        continue;
                    }

                    if (lexer->currentChar == '.' && !seen_dot && isdigit((unsigned char)charPeek(1, lexer))) {
                        seen_dot = true;
                        changePosition(1, lexer); // consume '.'
                        continue;
                    }
                    break;
                }

                return generateToken(TOKEN_LITERAL, LITERAL_NUMBER, startPos, lexer);
            } else {
                uint32_t info = 0;
                unsigned char unknownChar = (unsigned char)lexer->file[lexer->position];
                
                if (unknownChar > 127) info = 1;

                throwError(lexer->filename, lexer->fileSize, lexer->file, startPos, ERROR_UNKNOWN_CHARACTER, info, ERROR, lexer->file[lexer->position]);
                
                do {
                    changePosition(1, lexer);
                    unknownChar = (unsigned char)lexer->file[lexer->position];

                } while (unknownChar != 0 && (unknownChar & 0xC0) == 0x80);

                return generateToken(TOKEN_UNKNOWN, NONE, startPos, lexer);
            }
    }

    checkAssignments:
        if(charPeek(1, lexer) == '=' && charPeek(2, lexer) == '>') {
            changePosition(3, lexer);
            return generateToken(TOKEN_ASSIGN_OP_RIGHT, opState, startPos, lexer); 
        } else if (charPeek(1, lexer) == '=') {
            changePosition(2, lexer);
            return generateToken(TOKEN_ASSIGN_OP, opState, startPos, lexer);
        } else {
            changePosition(1, lexer); 
            return generateToken(TOKEN_OP, opState, startPos, lexer);
        }
}

Token consume(TokenType type, StateType state, ParserState* lexer) {

    if (checkType(type, current(lexer)) &&
        (state == -1 || checkState(state, lexer)))
        return current(lexer);

    Token currentToken = scanToken(lexer);

    const char* expectedWord = fetchTokenTypeString(type);

    char receivedWord[128];
    extractTokenText(lexer->file, currentToken, receivedWord, sizeof(receivedWord));

    throwError(lexer->filename, lexer->fileSize, lexer->file, currentToken.pos, ERROR_EXPECTED, type, ERROR, expectedWord, receivedWord);

    synchronize(lexer);

    return currentToken;
}

Token previous(ParserState* parser) {
    return parser->previousToken;
}

Token current(ParserState* parser) {
    return parser->currentToken;
}