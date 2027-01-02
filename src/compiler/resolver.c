#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "resolver.h"
#include "../vm/namespace.h"
#include "../vm/native.h"
#include "../vm/vm.h"

typedef struct {
    bool isAsync;
    bool isClassMethod;
    bool isGeneric;
    bool isInitializer;
    bool isInstanceMethod;
    bool isLambda;
    bool isVariadic;
    bool isVoid;
} ResolverAttribute;

struct ClassResolver {
    ClassResolver* enclosing;
    Token name;
    Token superClass;
	Token* typeParams;
	int typeParamCount;
    SymbolTable* symtab;
    int scopeDepth;
    bool isAnonymous;
    bool isGeneric;
    bool isReified;
    BehaviorType type;
};

struct FunctionResolver {
    FunctionResolver* enclosing;
    Token name;
	Token* typeParams;
	int typeParamCount;
    SymbolTable* symtab;
    int scopeDepth;
    int numLocals;
    int numUpvalues;
    int numGlobals;
    bool atBody;
    bool hasRequired;
    bool isReified;
    ResolverAttribute attribute;
};

static void semanticWarning(Resolver* resolver, const char* format, ...) {
    va_list args;
    va_start(args, format);
    fprintf(stderr, "[line %d] Semantic Warning: ", resolver->currentToken.line);
    vfprintf(stderr, format, args);
    va_end(args);
    fputs("\n", stderr);
}

static void semanticError(Resolver* resolver, const char* format, ...) {
    va_list args;
    va_start(args, format);
    fprintf(stderr, "[line %d] Semantic Error: ", resolver->currentToken.line);
    vfprintf(stderr, format, args);
    va_end(args);
    fputs("\n", stderr);
    resolver->hadError = true;
}

static ResolverAttribute resolverInitAttribute() {
    return (ResolverAttribute) {
        .isAsync = false,
        .isClassMethod = false,
        .isGeneric = false,
        .isInitializer = false,
        .isInstanceMethod = false,
        .isLambda = false,
        .isVariadic = false,
        .isVoid = false
    };
}

static void initClassResolver(Resolver* resolver, ClassResolver* _class, Token name, int scopeDepth, BehaviorType type) {
    _class->enclosing = resolver->currentClass;
    _class->name = name;
    _class->typeParams = NULL;
    _class->typeParamCount = 0;
    _class->symtab = NULL;
    _class->scopeDepth = scopeDepth;
    _class->isAnonymous = (name.length == 1 && name.start[0] == '@');
    _class->isGeneric = false;
    _class->isReified = false;
    _class->type = type;
    resolver->currentClass = _class;
}

static void endClassResolver(Resolver* resolver) {
	if (resolver->currentClass->typeParamCount > 0) {
        free(resolver->currentClass->typeParams);
    }

    resolver->currentClass = resolver->currentClass->enclosing;
}

static void initFunctionResolver(Resolver* resolver, FunctionResolver* function, Token name, int scopeDepth) {
    function->enclosing = resolver->currentFunction;
    function->name = name;
    function->typeParams = NULL;
	function->typeParamCount = 0;
    function->symtab = NULL;
    function->numLocals = 0;
    function->numUpvalues = 0;
    function->numGlobals = 0;

	function->atBody = false;
    function->hasRequired = false;
    function->isReified = false;
    function->scopeDepth = scopeDepth; 
    function->attribute = resolverInitAttribute();
    resolver->currentFunction = function;
    if (resolver->currentFunction->enclosing != NULL) resolver->isTopLevel = false;
}

static void endFunctionResolver(Resolver* resolver) {
    if (resolver->currentFunction->typeParamCount > 0) {
        free(resolver->currentFunction->typeParams);
	}

    resolver->currentFunction = resolver->currentFunction->enclosing;
    if (resolver->currentFunction == NULL || resolver->currentFunction->enclosing == NULL) {
        resolver->isTopLevel = true;
    }
}

void initResolver(VM* vm, Resolver* resolver, bool debugSymtab) {
    resolver->vm = vm;
    resolver->currentNamespace = emptyString(vm);
    resolver->currentClass = NULL;
    resolver->currentFunction = NULL;
    resolver->currentSymtab = NULL;
    resolver->globalSymtab = NULL;
    resolver->rootSymtab = NULL;
    resolver->nametab = newNameTable();

    resolver->rootClass = syntheticToken("Object");
    resolver->thisVar = syntheticToken("this");
    resolver->superVar = syntheticToken("super");
    resolver->loopDepth = 0;
    resolver->switchDepth = 0;
    resolver->tryDepth = 0;
    resolver->isTopLevel = true;
    resolver->debugSymtab = debugSymtab;
    resolver->hadError = false;
}

static int nextSymbolTableIndex(Resolver* resolver) {
    return resolver->vm->numSymtabs++;
}

static ObjString* getSymbolFullName(Resolver* resolver, Token token) {
    int length = resolver->currentNamespace->length + token.length + 1;
    char* fullName = bufferNewCString(length);
    memcpy(fullName, resolver->currentNamespace->chars, resolver->currentNamespace->length);
    fullName[resolver->currentNamespace->length] = '.';

    memcpy(fullName + resolver->currentNamespace->length + 1, token.start, token.length);
    fullName[length] = '\0';
    return takeStringPerma(resolver->vm, fullName, length);
}

static SymbolItem* insertSymbol(Resolver* resolver, Token token, SymbolCategory category, SymbolState state, TypeInfo* type, bool isMutable) {
    ObjString* symbol = createStringFromToken(resolver->vm, token);
    SymbolItem* item = newSymbolItemWithType(token, category, state, type);
	item->isMutable = isMutable;
    bool inserted = symbolTableSet(resolver->currentSymtab, symbol, item);

    if (inserted) return item;
    else {
        freeSymbolItem(item);
        return NULL;
    }
}

static void insertTypeParams(Resolver* resolver, ObjString* className) {
    TypeInfo* behaviorType = typeTableGet(resolver->vm->typetab, className);
    if (hasGenericParameters(behaviorType)) {
        TypeInfo* typeType = getNativeType(resolver->vm, "Type");
        BehaviorTypeInfo* genericBehaviorType = AS_BEHAVIOR_TYPE(behaviorType);

        for (int i = 0; i < genericBehaviorType->formalTypeParams->count; i++) {
            TypeInfo* typeParam = genericBehaviorType->formalTypeParams->elements[i];
			Token token = syntheticToken(typeParam->shortName->chars);
            insertSymbol(resolver, token, SYMBOL_CATEGORY_PLACEHOLDER, SYMBOL_STATE_ACCESSED, typeType, false);
        }
    }
}

static TypeInfo* insertPlaceholderType(Resolver* resolver, Token token) {
    ObjString* typeParamName = createStringFromToken(resolver->vm, token);
    TypeInfo* placeholderType = declareNativeTypeParameter(resolver->vm, typeParamName->chars);
    TypeInfo* existingType = typeTableGet(resolver->vm->currentModule->typeTab, typeParamName);
    if (existingType == NULL) {
        insertUserDefinedTypeIntoModule(resolver->vm, resolver->vm->currentModule, placeholderType, false);
    }
    return placeholderType;
}

static void importSymbols(Resolver* resolver, Ast* ast, ObjString* fullName, TypeInfo* type) {
    SymbolItem* item = insertSymbol(resolver, ast->token, SYMBOL_CATEGORY_GLOBAL, SYMBOL_STATE_DEFINED, type, false);
    item->isImported = true;
    insertTypeParams(resolver, fullName);
    nameTableSet(resolver->nametab, createStringFromToken(resolver->vm, ast->token), fullName);
}

static TypeInfo* getTypeFromImportedName(Resolver* resolver, ObjString* originalName, bool isMetaclass) {
    ObjString* fullName = nameTableGet(resolver->nametab, originalName);
    if (fullName != NULL) {
        if (isMetaclass) fullName = getMetaclassNameFromClass(resolver->vm, fullName);
        return typeTableGet(resolver->vm->typetab, fullName);
    }
	return NULL;
}

static TypeInfo* getTypeFromCurrentNamespace(Resolver* resolver, Token token, ObjString* fullName) {
	TypeInfo* type = NULL;
    ObjString* fullPath = locateSourceFileFromFullName(resolver->vm, fullName);

    if (sourceFileExists(fullPath) && loadModule(resolver->vm, fullPath)) {
        valueArrayWrite(resolver->vm, &resolver->vm->currentModule->dependencies, OBJ_VAL(fullPath));
        ObjString* metaclassName = getMetaclassNameFromClass(resolver->vm, fullName);
        type = typeTableGet(resolver->vm->typetab, metaclassName);
        insertSymbol(resolver, token, SYMBOL_CATEGORY_GLOBAL, SYMBOL_STATE_ACCESSED, type, false);
        insertTypeParams(resolver, fullName);
    }
    return type;
}

static TypeInfo* getTypeForSymbol(Resolver* resolver, Token token, bool isMetaclass, bool checkFormalParam) {
	if (token.length == 0) return NULL;
    ObjString* shortName = createStringFromToken(resolver->vm, token);
    ObjString* originalName = shortName;

    if (isMetaclass && !checkFormalParam) shortName = getMetaclassNameFromClass(resolver->vm, shortName);
    TypeInfo* type = typeTableGet(resolver->vm->typetab, shortName);
    ObjString* fullName = NULL;

    if (type == NULL) {
        fullName = concatenateString(resolver->vm, resolver->vm->langNamespace->fullName, shortName, ".");
        type = typeTableGet(resolver->vm->typetab, fullName);

        if (type == NULL) {
            fullName = concatenateString(resolver->vm, resolver->currentNamespace, shortName, ".");
            type = typeTableGet(resolver->vm->typetab, fullName);

            if (type == NULL) {
				type = getTypeFromImportedName(resolver, originalName, isMetaclass);

                if (type == NULL) {
                    type = getTypeFromCurrentNamespace(resolver, token, fullName);
                    
                    if (type == NULL) {
                        SymbolItem* item = symbolTableLookup(resolver->currentSymtab, originalName);
                        if (item != NULL) {
                            if (checkFormalParam && item->category == SYMBOL_CATEGORY_PLACEHOLDER) {
                                type = insertPlaceholderType(resolver, item->token);
                            }
                            else type = item->type;
                        }

                        if (type == NULL) {
                            if (resolver->vm->config.flagUndefinedType == 1) semanticWarning(resolver, "Type '%s' is undefined.", originalName->chars);
                            else if (resolver->vm->config.flagUndefinedType == 2) semanticError(resolver, "Type '%s' is undefined.", originalName->chars);
                        }
                    }
                }
            }
        }
    }
    return type;
}

static void setCallableTypeAttributes(Ast* ast, CallableTypeInfo* callableType) {
    callableType->attribute.isClassMethod = ast->attribute.isClass;
    callableType->attribute.isGeneric = ast->attribute.isGeneric;
    callableType->attribute.isInitializer = ast->attribute.isInitializer;
    callableType->attribute.isInstanceMethod = !ast->attribute.isClass;
    callableType->attribute.isLambda = ast->attribute.isLambda;
	callableType->attribute.isReified = ast->attribute.isReified;
    callableType->attribute.isVariadic = ast->attribute.isVariadic;
    callableType->attribute.isVoid = ast->attribute.isVoid;
}

static SymbolItem* findThis(Resolver* resolver) {
    ObjString* symbol = createStringFromToken(resolver->vm, resolver->thisVar);
    SymbolItem* item = symbolTableGet(resolver->currentSymtab, symbol);

    if (item == NULL) {
        ObjString* className = getSymbolFullName(resolver, resolver->currentClass->name);
        SymbolCategory category = (resolver->currentFunction->symtab->scope == SYMBOL_SCOPE_METHOD) ? SYMBOL_CATEGORY_LOCAL : SYMBOL_CATEGORY_UPVALUE;
        item = newSymbolItem(resolver->thisVar, category, SYMBOL_STATE_ACCESSED);

        if (resolver->currentFunction->attribute.isClassMethod) {
            ObjString* metaclassName = getMetaclassNameFromClass(resolver->vm, className);
            item->type = typeTableGet(resolver->vm->typetab, metaclassName);
        }
        else item->type = typeTableGet(resolver->vm->typetab, className);
        symbolTableSet(resolver->currentSymtab, symbol, item);
    }

    return item;
}

static BehaviorTypeInfo* insertMetaclassType(Resolver* resolver, ObjString* classShortName, ObjString* classFullName) {
    ObjString* metaclassShortName = getMetaclassNameFromClass(resolver->vm, classShortName);
    ObjString* metaclassFullName = getMetaclassNameFromClass(resolver->vm, classFullName);
    return typeTableInsertBehavior(resolver->vm->typetab, TYPE_CATEGORY_CLASS, metaclassShortName, metaclassFullName, NULL);
}

static TypeInfo* insertBehaviorType(Resolver* resolver, Ast* ast, TypeCategory category) {
    ObjString* shortName = createStringFromToken(resolver->vm, ast->token);
    ObjString* fullName = getSymbolFullName(resolver, ast->token);
    BehaviorTypeInfo* behaviorType = typeTableInsertBehavior(resolver->vm->typetab, category, shortName, fullName, NULL);

    if (ast->attribute.isGeneric) {
        Ast* typeParams = astLastChild(ast);
        for (int i = 0; i < typeParams->children->count; i++) {
            Ast* typeParam = astGetChild(typeParams, i);
			TypeInfo* placeholderType = insertPlaceholderType(resolver, typeParam->token);
            TypeInfoArrayAdd(behaviorType->formalTypeParams, placeholderType);
        }
    }

    switch (category) {
        case TYPE_CATEGORY_CLASS:
            return (TypeInfo*)insertMetaclassType(resolver, shortName, fullName);
        case TYPE_CATEGORY_METACLASS:
            return getNativeType(resolver->vm, "Metaclass");
        case TYPE_CATEGORY_TRAIT:
            return getNativeType(resolver->vm, "Trait");
        default:
            return (TypeInfo*)behaviorType;
	}
}

static void bindSuperclassType(Resolver* resolver, Token currentClass, Ast* superclass) {
	BehaviorTypeInfo* currentClassType = AS_BEHAVIOR_TYPE(getTypeForSymbol(resolver, currentClass, false, false));
    TypeInfo* superclassType = (superclass->type != NULL) ? superclass->type : getTypeForSymbol(resolver, superclass->token, false, false);    
    if (superclassType == NULL) return;
    currentClassType->superclassType = superclassType;

    BehaviorTypeInfo* superclassBehaviorType = AS_BEHAVIOR_TYPE(getInnerBaseType(superclassType));
    BehaviorTypeInfo* currentMetaclassType = AS_BEHAVIOR_TYPE(typeTableGet(resolver->vm->typetab, getMetaclassNameFromClass(resolver->vm, currentClassType->baseType.fullName)));
	if (superclassBehaviorType->isReified) currentClassType->isReified = true;
    
    TypeInfo* superMetaclassType = typeTableGet(resolver->vm->typetab, getMetaclassNameFromClass(resolver->vm, superclassBehaviorType->baseType.fullName));
    currentMetaclassType->superclassType = superMetaclassType;
    typeTableFieldsInherit(currentClassType, superclassType);
}

static void bindTraitType(Resolver* resolver, Token currentClass, Token trait) {
    BehaviorTypeInfo* currentClassType = AS_BEHAVIOR_TYPE(getTypeForSymbol(resolver, currentClass, false, false));
    TypeInfo* traitType = getTypeForSymbol(resolver, trait, false, false);
    if (traitType == NULL) return;

    for (int i = 0; i < currentClassType->traitTypes->count; i++) {
        TypeInfo* existingTraitType = currentClassType->traitTypes->elements[i];
        if (existingTraitType->id == traitType->id) return;
    }

	BehaviorTypeInfo* traitBehaviorType = AS_BEHAVIOR_TYPE(traitType);
	if (traitBehaviorType->isReified) currentClassType->isReified = true;
    TypeInfoArrayAdd(currentClassType->traitTypes, traitType);
}

static void bindTraitTypes(Resolver* resolver, Token currentClass, Ast* ast) {
    if (!astHasChild(ast)) return;
    for (int i = 0; i < ast->children->count; i++) {
        Ast* trait = astGetChild(ast, i);
        if (tokensEqual(&currentClass, &trait->token)) {
            semanticError(resolver, "A trait cannot inherit from itself.");
        }
        else if (trait->attribute.isFunction) {
            semanticError(resolver, "A trait cannot be a callable type.");
        }
        else if (trait->attribute.isClass) {
            semanticError(resolver, "A trait cannot be metaclass type.");
        }
        else if (trait->attribute.isUnion) {
            semanticError(resolver, "A trait cannot be a union type.");
            continue;
        }
        bindTraitType(resolver, currentClass, trait->token);
    }
}

static void checkUnusedImports(Resolver* resolver, int flag) {
    for (int i = 0; i < resolver->currentSymtab->capacity; i++) {
        SymbolEntry* entry = &resolver->currentSymtab->entries[i];
        if (entry->key == NULL) continue;
        else if (entry->value->isImported && entry->value->state == SYMBOL_STATE_DEFINED) {
            if (flag == 1) semanticWarning(resolver, "Type '%s' is imported but never used.", entry->key->chars);
            else if (flag == 2) semanticError(resolver, "Type '%s' is imported but never used.", entry->key->chars);
        }
    }
}

static void checkUnusedVariables(Resolver* resolver, int flag) {
    for (int i = 0; i < resolver->currentSymtab->capacity; i++) {
        SymbolEntry* entry = &resolver->currentSymtab->entries[i];
        if (entry->key == NULL) continue;
        else if (entry->value->state == SYMBOL_STATE_DECLARED || entry->value->state == SYMBOL_STATE_DEFINED) {
            if (entry->value->category == SYMBOL_CATEGORY_PLACEHOLDER) continue;
            if (flag == 1) semanticWarning(resolver, "Variable '%s' is declared but never used.", entry->key->chars);
            else if (flag == 2) semanticError(resolver, "Variable '%s' is declared but never used.", entry->key->chars);
        }
    }
}

static void checkUnmodifiedVariables(Resolver* resolver, int flag) {
    for (int i = 0; i < resolver->currentSymtab->capacity; i++) {
        SymbolEntry* entry = &resolver->currentSymtab->entries[i];
        if (entry->key == NULL) continue;
        else if (entry->value->isMutable && entry->value->state != SYMBOL_STATE_MODIFIED) {
            if (flag == 1) semanticWarning(resolver, "Mutable variable '%s' is defined but never modified.", entry->key->chars);
            else if (flag == 2) semanticError(resolver, "Mutable variable '%s' is defined but never modified.", entry->key->chars);
        }
    }
}

static void beginScope(Resolver* resolver, Ast* ast, SymbolScope scope) {
    resolver->currentSymtab = newSymbolTable(nextSymbolTableIndex(resolver), resolver->currentSymtab, scope, resolver->currentSymtab->depth + 1);
    ast->symtab = resolver->currentSymtab;
    if (isFunctionScope(scope)) resolver->currentFunction->symtab = resolver->currentSymtab;
    if (isClassScope(scope)) resolver->currentClass->symtab = resolver->currentSymtab;
    if (resolver->isTopLevel) resolver->globalSymtab = resolver->currentSymtab;
}

static void endScope(Resolver* resolver) {
    if (resolver->debugSymtab) symbolTableOutput(resolver->currentSymtab);
    checkUnusedVariables(resolver, resolver->vm->config.flagUnusedVariable);
    checkUnmodifiedVariables(resolver, resolver->vm->config.flagMutableVariable);
    resolver->currentSymtab = resolver->currentSymtab->parent;
    if (resolver->isTopLevel) resolver->globalSymtab = resolver->currentSymtab;
}

static SymbolItem* declareVariable(Resolver* resolver, Ast* ast, bool isMutable) {
    SymbolCategory category = (resolver->currentSymtab == resolver->rootSymtab) ? SYMBOL_CATEGORY_GLOBAL : SYMBOL_CATEGORY_LOCAL;
    ObjString* name = createStringFromToken(resolver->vm, ast->token);
    Token token = ast->token;

    if (ast->kind == AST_DECL_METHOD) category = SYMBOL_CATEGORY_METHOD;
    else if (ast->kind == AST_DECL_FIELD) {
        category = SYMBOL_CATEGORY_FIELD;
        if (ast->attribute.isClass) {
            ObjString* symbol = concatenateString(resolver->vm, newStringPerma(resolver->vm, "class"), name, " ");
            token = syntheticToken(symbol->chars);
        }
    }

    SymbolItem* item = insertSymbol(resolver, token, category, SYMBOL_STATE_DECLARED, NULL, isMutable);
    if (item == NULL) {
        semanticError(resolver, "Already a variable with name '%s' in this scope.", name->chars);
    }
    return item;
}

static SymbolItem* defineVariable(Resolver* resolver, Ast* ast) {
    ObjString* symbol = createStringFromToken(resolver->vm, ast->token);
    SymbolItem* item = symbolTableLookup(resolver->currentSymtab, symbol);
    if (item == NULL) semanticError(resolver, "Variable name '%s' does not exist in this scope.");
    else item->state = SYMBOL_STATE_DEFINED;
    return item;
}

static SymbolItem* findLocal(Resolver* resolver, Ast* ast) {
    SymbolTable* currentSymtab = resolver->currentSymtab;
    SymbolTable* functionSymtab = resolver->currentFunction->symtab;
    ObjString* symbol = createStringFromToken(resolver->vm, ast->token);
    SymbolItem* item = NULL;

    do {
        item = symbolTableGet(currentSymtab, symbol);
        if (item != NULL || currentSymtab->id == functionSymtab->id) {
            break;
        }
        currentSymtab = currentSymtab->parent;
    } while (currentSymtab != NULL);

    if (item != NULL && item->state == SYMBOL_STATE_DEFINED) item->state = SYMBOL_STATE_ACCESSED;
    return item;
}

static void assignLocal(Resolver* resolver, SymbolItem* item) {
    item->state = SYMBOL_STATE_MODIFIED;
    if (item->category != SYMBOL_CATEGORY_LOCAL) {
        SymbolTable* currentSymtab = resolver->currentFunction->enclosing->symtab;
        ObjString* symbol = createStringFromToken(resolver->vm, item->token);
        SymbolItem* local = NULL;

        do {
            item = symbolTableGet(currentSymtab, symbol);
            if (item != NULL) {
                item->state = SYMBOL_STATE_MODIFIED;
                if(item->category == SYMBOL_CATEGORY_LOCAL) return;
            }
            currentSymtab = currentSymtab->parent;
        } while (currentSymtab != NULL);
    }
}

static SymbolItem* addUpvalue(Resolver* resolver, SymbolItem* item) {
    if (item->state == SYMBOL_STATE_DEFINED) item->state = SYMBOL_STATE_ACCESSED;
    return insertSymbol(resolver, item->token, SYMBOL_CATEGORY_UPVALUE, SYMBOL_STATE_ACCESSED, item->type, item->isMutable);
}

static SymbolItem* findUpvalue(Resolver* resolver, Ast* ast) {
    if (resolver->currentFunction->enclosing == NULL) return NULL;
    SymbolTable* currentSymtab = resolver->currentFunction->enclosing->symtab;
    ObjString* symbol = createStringFromToken(resolver->vm, ast->token);
    FunctionResolver* functionResolver = resolver->currentFunction->enclosing;
    SymbolItem* item = NULL;

    do {
        if (functionResolver->enclosing == NULL) break;
        item = symbolTableGet(currentSymtab, symbol);
        if (item != NULL && item->category != SYMBOL_CATEGORY_GLOBAL) {
			if (item->state == SYMBOL_STATE_DEFINED) item->state = SYMBOL_STATE_ACCESSED;
            return addUpvalue(resolver, item);
        }

        if (currentSymtab->id == functionResolver->symtab->id) {
            functionResolver = functionResolver->enclosing;
        }
        currentSymtab = currentSymtab->parent;
    } while (currentSymtab != NULL);

    return NULL;
}

static SymbolItem* findGlobal(Resolver* resolver, Ast* ast) {
    ObjString* symbol = createStringFromToken(resolver->vm, ast->token);
    SymbolItem* item = symbolTableGet(resolver->globalSymtab, symbol);

    if (item == NULL) {
        item = symbolTableGet(resolver->rootSymtab, symbol);
        if (item == NULL) {
            item = symbolTableGet(resolver->vm->symtab, symbol);
        }

        if (item != NULL) {
            if (item->state == SYMBOL_STATE_DEFINED) item->state = SYMBOL_STATE_ACCESSED;
            return insertSymbol(resolver, ast->token, SYMBOL_CATEGORY_GLOBAL, SYMBOL_STATE_ACCESSED, item->type, item->isMutable);
        }
    }
	else if (item->state == SYMBOL_STATE_DEFINED) item->state = SYMBOL_STATE_ACCESSED;
    return item;
}

static void checkMutability(Resolver* resolver, SymbolItem* item) {
    if (!item->isMutable) {
        ObjString* name = createStringFromToken(resolver->vm, item->token);
        switch (item->category) {
            case SYMBOL_CATEGORY_LOCAL:
                semanticError(resolver, "Cannot assign to immutable local variable '%s'.", name->chars);
                break;
            case SYMBOL_CATEGORY_UPVALUE:
                semanticError(resolver, "Cannot assign to immutable captured upvalue '%s'.", name->chars);
                break;
            case SYMBOL_CATEGORY_GLOBAL:
                semanticError(resolver, "Cannot assign to immutable global variables '%s'.", name->chars);
                break;
            default:
                break;
        }
    }
}

static void insertLiteralType(Resolver* resolver, Ast* ast, const char* name) {
    ast->type = getNativeType(resolver->vm, name);
}

static void insertParamType(Resolver* resolver, Ast* ast, bool hasType) {
    if (hasType) {
        resolveChild(resolver, ast, 0);
        Ast* paramType = astGetChild(ast, 0);
        ast->type = paramType->type;
    }

    switch (resolver->currentFunction->symtab->scope) {
        case SYMBOL_SCOPE_FUNCTION: {
            ObjString* functionName = createStringFromToken(resolver->vm, resolver->currentFunction->name);
            CallableTypeInfo* functionType = AS_CALLABLE_TYPE(typeTableGet(resolver->vm->typetab, functionName));  
            if (functionType != NULL && functionType->paramTypes != NULL) {
                TypeInfoArrayAdd(functionType->paramTypes, ast->type);
                if (ast->attribute.isVariadic) functionType->attribute.isVariadic = true;
            }
            break;
        }
        case SYMBOL_SCOPE_METHOD: {
            if (!resolver->currentClass->isAnonymous) {
                TypeInfo* baseType = getTypeForSymbol(resolver, resolver->currentClass->name, false, false);
                if (resolver->currentFunction->attribute.isClassMethod) {
                    ObjString* metaclassName = getMetaclassNameFromClass(resolver->vm, baseType->fullName);
                    baseType = typeTableGet(resolver->vm->typetab, metaclassName);
                }

                BehaviorTypeInfo* behaviorType = AS_BEHAVIOR_TYPE(baseType);
                ObjString* methodName = createStringFromToken(resolver->vm, resolver->currentFunction->name);
                MethodTypeInfo* methodType = AS_METHOD_TYPE(typeTableGet(behaviorType->methods, methodName));

                if (methodType != NULL && methodType->declaredType->paramTypes != NULL) {
                    TypeInfoArrayAdd(methodType->declaredType->paramTypes, ast->type);
                    if (ast->attribute.isVariadic) methodType->declaredType->attribute.isVariadic = true;
                }
            }
            break;
        }
        default: 
            break;
    }
}

static void astHandleInitializer(Resolver* resolver, Ast* ast) {
    if (strncmp(ast->token.start, resolver->vm->initString->chars, ast->token.length) == 0) {
        ast->attribute.isInitializer = true;
    }
}

static TypeInfo* astInsertHigherOrderType(Resolver* resolver, Ast* ast, TypeInfo* type) {
    char* shortName = createTypeName(type, false);
	char* fullName = createTypeName(type, true);
    ast->type = type;
	ast->type->shortName = takeStringPerma(resolver->vm, shortName, (int)strlen(shortName));
	ast->type->fullName = takeStringPerma(resolver->vm, fullName, (int)strlen(fullName));
	
    TypeInfo* existingType = typeTableGet(resolver->vm->typetab, ast->type->fullName);
    if (existingType == NULL) {
        insertUserDefinedTypeIntoModule(resolver->vm, resolver->vm->currentModule, ast->type, true);
    }
    else {
        ast->type = existingType;
		freeTypeInfo(type);
    }
    return ast->type;
}

static TypeInfo* findCallableTypeParams(Resolver* resolver, Ast* ast, Token* token) {
    Ast* typeParams = ast->sibling;
    int numChild = astNumChild(typeParams);

    for (int i = 0; i < numChild; i++) {
        Ast* typeParam = astGetChild(typeParams, i);
        if (tokensEqual(token, &typeParam->token)) {
			return insertPlaceholderType(resolver, typeParam->token);
        }
    }
    return NULL;
}

static CallableTypeInfo* findCallableTypeFromAst(Resolver* resolver, Ast* ast) {
	char* callableName = bufferNewCString(UINT16_MAX);
	size_t length = 0;
	Ast* returnType = astGetChild(ast, 0);
	char* returnTypeName = returnType->type != NULL ? createTypeName(returnType->type, true) : "dynamic";
	size_t returnTypeLength = strlen(returnTypeName);

    memcpy(callableName + length, " fun", 4);
    length += 4;
	memcpy(callableName, returnTypeName, returnTypeLength);
	length += returnTypeLength;
	callableName[length++] = '(';
	Ast* params = astGetChild(ast, 1);

    if (!params->attribute.isVariadic) {
        for (int i = 0; i < params->children->count; i++) {
            if (i > 0) {
                callableName[length++] = ',';
                callableName[length++] = ' ';
            }

            Ast* param = params->children->elements[i];
            char* paramTypeName = param->type != NULL ? createTypeName(param->type, true) : "dynamic";
            size_t paramTypeLength = strlen(paramTypeName);
            memcpy(callableName + length, paramTypeName, paramTypeLength);
            length += paramTypeLength;
        }
    }
    else {
        memcpy(callableName + length, "...", 3);
        length += 3;
		Ast* param = astGetChild(params, 0);
		
        char* paramTypeName = param->type != NULL ? createTypeName(param->type, true) : "dynamic";
		size_t paramTypeLength = strlen(paramTypeName);
		memcpy(callableName + length, paramTypeName, paramTypeLength);
		length += paramTypeLength;
    }

	callableName[length++] = ')';
	callableName[length] = '\0';
	ObjString* fullCallableName = takeStringPerma(resolver->vm, callableName, (int)length);
	return AS_CALLABLE_TYPE(typeTableGet(resolver->vm->typetab, fullCallableName));
}

static CallableTypeInfo* insertCallableType(Resolver* resolver, Ast* ast, bool isAsync, bool isGeneric, bool isLambda, bool isReified, bool isVariadic, bool isVoid) {
    CallableTypeInfo* existingCallableType = findCallableTypeFromAst(resolver, ast);
    if (existingCallableType != NULL) {
		ast->type = (TypeInfo*)existingCallableType;
        insertUserDefinedTypeIntoModule(resolver->vm, resolver->vm->currentModule, ast->type, false);
        return existingCallableType;
    }
    
    Ast* returnType = astGetChild(ast, 0);
    if (isGeneric && returnType->type == NULL) {
        returnType->type = findCallableTypeParams(resolver, ast, &returnType->token);
    }
    CallableTypeInfo* callableType = newCallableTypeInfo(resolver->vm->typetab->count + 1, TYPE_CATEGORY_CALLABLE, emptyString(resolver->vm), returnType->type);
    
    if (callableType != NULL) {
        callableType->attribute.isGeneric = isGeneric;
        callableType->attribute.isLambda = isLambda;
		callableType->attribute.isReified = isReified;
        callableType->attribute.isVariadic = isVariadic;
        callableType->attribute.isVoid = isVoid;

        Ast* params = astGetChild(ast, 1);
        for (int i = 0; i < params->children->count; i++) {
            Ast* param = params->children->elements[i];
            if (isGeneric && param->type == NULL && astHasChild(param)) {
                Ast* paramType = astGetChild(param, 0);
                param->type = paramType->type = findCallableTypeParams(resolver, ast, &paramType->token);
            }
            TypeInfoArrayAdd(callableType->paramTypes, param->type);
        }

        if (astHasTypeParameters(ast)) {
            Ast* typeParams = astGetTypeParameters(ast);
            for (int i = 0; i < typeParams->children->count; i++) {
                Ast* typeParam = astGetChild(typeParams, i);
                resolveChild(resolver, typeParams, i);
				TypeInfo* placeholderType = insertPlaceholderType(resolver, typeParam->token);
                TypeInfoArrayAdd(callableType->formalTypeParams, placeholderType);
            }
        }

		callableType = AS_CALLABLE_TYPE(astInsertHigherOrderType(resolver, ast, (TypeInfo*)callableType));
    }
    return callableType;
}

static GenericTypeInfo* findGenericTypeFromAst(Resolver* resolver, Ast* ast) {
    char* genericName = bufferNewCString(UINT16_MAX);
    size_t length = 0;
    TypeInfo* rawType = getTypeForSymbol(resolver, ast->token, false, true);

    char* rawTypeName = rawType->fullName->chars;
    size_t rawTypeLength = rawType->fullName->length;
    memcpy(genericName, rawTypeName, rawTypeLength);
    length += rawTypeLength;
	genericName[length++] = '<';

	Ast* typeParams = astGetChild(ast, 0);
	for (int i = 0; i < typeParams->children->count; i++) {
        if (i > 0) {
            genericName[length++] = ',';
            genericName[length++] = ' ';
        }

		Ast* typeParam = typeParams->children->elements[i];
		char* typeParamName = typeParam->type != NULL ? createTypeName(typeParam->type, true) : "dynamic";
		size_t typeParamLength = strlen(typeParamName);
		memcpy(genericName + length, typeParamName, typeParamLength);
		length += typeParamLength;
	}

    genericName[length++] = '>';
	genericName[length] = '\0';
	ObjString* fullGenericName = takeStringPerma(resolver->vm, genericName, (int)length);
	return AS_GENERIC_TYPE(typeTableGet(resolver->vm->typetab, fullGenericName));
}

static UnionTypeInfo* findUnionTypeFromAst(Resolver* resolver, Ast* ast) {
    char* unionName = bufferNewCString(UINT16_MAX);
    size_t length = 0;

    for (int i = 0; i < astNumChild(ast); i++) {
        if (i > 0) {
            memcpy(unionName + length, " | ", 3);
            length += 3;
        }

        Ast* typeParam = astGetChild(ast, i);
        char* typeParamName = typeParam->type != NULL ? createTypeName(typeParam->type, true) : "dynamic";
        size_t typeParamLength = strlen(typeParamName);
        memcpy(unionName + length, typeParamName, typeParamLength);
        length += typeParamLength;
    }

    unionName[length] = '\0';
    ObjString* fullUnionName = takeStringPerma(resolver->vm, unionName, (int)length);
    return AS_UNION_TYPE(typeTableGet(resolver->vm->typetab, fullUnionName));
}

static void insertTypeParameter(Resolver* resolver, Ast* ast, int index, GenericTypeInfo* genericType) {
    if (ast->type == NULL && astNumChild(ast) == 0) {
        ast->type = insertPlaceholderType(resolver, ast->token);
    }
    TypeInfoArrayAdd(genericType->actualTypeParams, ast->type);
}

static GenericTypeInfo* insertGenericType(Resolver* resolver, Ast* ast) {
    ObjString* typeName = createStringFromToken(resolver->vm, ast->token);
    TypeInfo* rawType = getTypeForSymbol(resolver, ast->token, false, true);
    if (!hasGenericParameters(rawType)) {
        if(rawType != NULL) semanticError(resolver, "Type %s cannot accept generic parameters.", typeName->chars);
        return NULL;
    }

    Ast* typeParams = astGetChild(ast, 0);
    TypeInfoArray* formalTypeParams = getTypeParameters(rawType);
	if (typeParams->children->count != formalTypeParams->count) {
		semanticError(resolver, "Type %s expects %d generic parameters, but %d were provided.", typeName->chars, formalTypeParams->count, typeParams->children->count);
		return NULL;
	}

	GenericTypeInfo* existingGenericType = findGenericTypeFromAst(resolver, ast);
	if (existingGenericType != NULL) {
        ast->type = (TypeInfo*)existingGenericType;
        insertUserDefinedTypeIntoModule(resolver->vm, resolver->vm->currentModule, ast->type, false);
		return existingGenericType;
	}

    GenericTypeInfo* genericType = newGenericTypeInfo(-1, rawType->shortName, rawType->fullName, rawType);
    if (genericType != NULL) {
        for (int i = 0; i < typeParams->children->count; i++) {
            Ast* typeParam = typeParams->children->elements[i];
            insertTypeParameter(resolver, typeParam, i, genericType);
        }

        genericType = AS_GENERIC_TYPE(astInsertHigherOrderType(resolver, ast, (TypeInfo*)genericType));
    }
    return genericType;
}

static AliasTypeInfo* insertAliasType(Resolver* resolver, Ast* ast) {
    ObjString* alias = createStringFromToken(resolver->vm, ast->token);
    Ast* typeDef = astGetChild(ast, 0);
    if (typeDef->type == NULL) {
        semanticError(resolver, "Alias type '%s' must have a valid target type.", alias->chars);
        return NULL;
    }

	TypeInfo* targetType = getAliasTargetType(typeDef->type);
    AliasTypeInfo* aliasType = newAliasTypeInfo(-1, alias, alias, targetType);
    aliasType->baseType.hash = hashTypeInfo((TypeInfo*)aliasType);
    typeTableSet(resolver->vm->typetab, alias, (TypeInfo*)aliasType);
	insertUserDefinedTypeIntoModule(resolver->vm, resolver->vm->currentModule, (TypeInfo*)aliasType, false);
    
    if (ast->attribute.isGeneric) {
        Ast* typeParams = astLastChild(ast);
        for (int i = 0; i < typeParams->children->count; i++) {
            Ast* typeParam = astGetChild(typeParams, i);
            resolveChild(resolver, typeParams, i);
			TypeInfo* placeholderType = insertPlaceholderType(resolver, typeParam->token);
            TypeInfoArrayAdd(aliasType->formalTypeParams, placeholderType);
        }
    }
    return aliasType;
}

static AliasTypeInfo* insertGenericAliasType(Resolver* resolver, Ast* ast) {
    Ast* typeParams = astGetChild(ast, 0);
    TypeInfo* targetType = getTypeForSymbol(resolver, ast->token, false, false);
    AliasTypeInfo* aliasType = newAliasTypeInfo(resolver->vm->typetab->count + 1, targetType->shortName, targetType->fullName, targetType);

    for (int i = 0; i < typeParams->children->count; i++) {
        Ast* typeParam = astGetChild(typeParams, i);
        TypeInfo* type = getTypeForSymbol(resolver, typeParam->token, false, true);
        TypeInfoArrayAdd(aliasType->formalTypeParams, type);
    }

    return AS_ALIAS_TYPE(astInsertHigherOrderType(resolver, ast, (TypeInfo*)aliasType));
}

static UnionTypeInfo* insertUnionType(Resolver* resolver, Ast* ast) {
    bool hasDynamicMember = false;
    for (int i = 0; i < astNumChild(ast); i++) {
        Ast* memberType = astGetChild(ast, i);
        if (memberType->attribute.isDynamic) {
            hasDynamicMember = true;
        }
        else if (memberType->type == NULL) {
            if (resolver->vm->config.flagUndefinedType != 2) {
                ObjString* memberName = createStringFromToken(resolver->vm, memberType->token);
                semanticError(resolver, "Cannot form union with unresolved type '%s'.", memberName->chars);
            }
            return NULL;
        }
    }

    if (hasDynamicMember) {
        ast->type = NULL;
        return NULL;
    }

    UnionTypeInfo* existingUnionType = findUnionTypeFromAst(resolver, ast);
    if (existingUnionType != NULL) {
        ast->type = (TypeInfo*)existingUnionType;
        insertUserDefinedTypeIntoModule(resolver->vm, resolver->vm->currentModule, ast->type, false);
        return existingUnionType;
    }

    UnionTypeInfo* unionType = newUnionTypeInfo(resolver->vm->typetab->count + 1, emptyString(resolver->vm), emptyString(resolver->vm));
    for (int i = 0; i < astNumChild(ast); i++) {
        Ast* typeParam = astGetChild(ast, i);
        TypeInfoArrayAdd(unionType->memberTypes, typeParam->type);
    }
    
    reduceUnionMemberTypes(unionType);
    return AS_UNION_TYPE(astInsertHigherOrderType(resolver, ast, (TypeInfo*)unionType));
}

static SymbolItem* getVariable(Resolver* resolver, Ast* ast) {
    ObjString* symbol = createStringFromToken(resolver->vm, ast->token);
    SymbolItem* item = findLocal(resolver, ast);
    if (item != NULL) return item;

    item = findUpvalue(resolver, ast);
    return (item != NULL) ? item : findGlobal(resolver, ast);
}

static void parameters(Resolver* resolver, Ast* ast) {
    if (!astHasChild(ast)) return;
    for (int i = 0; i < ast->children->count; i++) {
        resolveChild(resolver, ast, i);
    }
}

static void block(Resolver* resolver, Ast* ast) {
    Ast* stmts = astGetChildInitSymtab(ast, 0);
    for (int i = 0; i < stmts->children->count; i++) {
        resolveChild(resolver, stmts, i);
    }
}

static void typeParameters(Resolver* resolver, Ast* ast, bool isClassDecl, bool isFunctionDecl) {
    Ast* typeParams = astGetTypeParameters(ast);
    if (typeParams == NULL) return;
	Token* typeParamTokens = (Token*)malloc(sizeof(Token) * typeParams->children->count);
	ABORT_IFNULL(typeParamTokens, "Failed to allocate memory for resolver type parameter tokens.");

    for (int i = 0; i < typeParams->children->count; i++) {
        resolveChild(resolver, typeParams, i);
        Ast* typeParam = astGetChild(typeParams, i);
        insertSymbol(resolver, typeParam->token, SYMBOL_CATEGORY_PLACEHOLDER, SYMBOL_STATE_DEFINED, NULL, false);
		typeParamTokens[i] = typeParam->token;
    }

    if (isClassDecl) {
        resolver->currentClass->typeParams = typeParamTokens; 
		resolver->currentClass->typeParamCount = typeParams->children->count;
    }
    else if (isFunctionDecl) {
        resolver->currentFunction->typeParams = typeParamTokens;
		resolver->currentFunction->typeParamCount = typeParams->children->count;
    }
}

static bool isBehaviorTypeParameter(Resolver* resolver, Token token) {
    if (resolver->currentClass == NULL || resolver->currentClass->typeParams == NULL) {
        return false;
    }

    for (int i = 0; resolver->currentClass->typeParams[i].length != 0; i++) {
        if (tokensEqual(&token, &resolver->currentClass->typeParams[i])) {
            return true;
        }
    }
    return false;
}

static bool isFunctionTypeParameter(Resolver* resolver, Token token) {
    if (resolver->currentFunction->typeParams == NULL) {
        return false;
    }

    for (int i = 0; resolver->currentFunction->typeParams[i].length != 0; i++) {
        if (tokensEqual(&token, &resolver->currentFunction->typeParams[i])) return true;
    }
    return false;
}

static void reifyTypeParameters(Resolver* resolver, Token token) {
    if (isBehaviorTypeParameter(resolver, token)) {
        resolver->currentClass->isReified = true;
    }
    else if (isFunctionTypeParameter(resolver, token)) {
        resolver->currentFunction->isReified = true;
    }
}

static void function(Resolver* resolver, Ast* ast, bool isLambda, bool isAsync) {
    FunctionResolver functionResolver;
    initFunctionResolver(resolver, &functionResolver, ast->token, resolver->currentFunction->scopeDepth + 1);
    functionResolver.attribute.isAsync = isAsync;
    functionResolver.attribute.isClassMethod = ast->attribute.isClass;
    functionResolver.attribute.isGeneric = false;
    functionResolver.attribute.isInitializer = ast->attribute.isInitializer;
    functionResolver.attribute.isInstanceMethod = !ast->attribute.isClass;
    functionResolver.attribute.isLambda = isLambda;
    functionResolver.attribute.isVoid = ast->attribute.isVoid;

    SymbolScope scope = (ast->kind == AST_DECL_METHOD) ? SYMBOL_SCOPE_METHOD : SYMBOL_SCOPE_FUNCTION;
    beginScope(resolver, ast, scope);
	if (astHasTypeParameters(ast)) {
        functionResolver.attribute.isGeneric = true;
        typeParameters(resolver, ast, false, true);
    }

    Ast* returnType = astGetChild(ast, 0);
    returnType = astGetChildInitSymtab(ast, 0);
    if (!ast->attribute.isVoid) resolveChild(resolver, ast, 0);
    else returnType->type = typeTableGet(resolver->vm->typetab, resolver->vm->voidString);

    Ast* params = astGetChild(ast, 1);
    params = astGetChildInitSymtab(ast, 1);
    resolveChild(resolver, ast, 1);

    Ast* blk = astGetChild(ast, 2);
    blk = astGetChildInitSymtab(ast, 2);
	functionResolver.atBody = true;
    block(resolver, blk);
    endScope(resolver);

    if (functionResolver.isReified) {
        ast->attribute.isReified = true;
    }
    insertCallableType(resolver, ast, functionResolver.attribute.isAsync, functionResolver.attribute.isGeneric, functionResolver.attribute.isLambda, ast->attribute.isReified, functionResolver.attribute.isVariadic, functionResolver.attribute.isVoid);
    endFunctionResolver(resolver);
}

static void behavior(Resolver* resolver, BehaviorType type, Ast* ast) {
    Token name = ast->token;
    ClassResolver classResolver;
    initClassResolver(resolver, &classResolver, name, resolver->currentFunction->scopeDepth + 1, type);

    int childIndex = 0;
	SymbolScope scope = (type == BEHAVIOR_TRAIT) ? SYMBOL_SCOPE_TRAIT : SYMBOL_SCOPE_CLASS;
    beginScope(resolver, ast, scope);
    
    if (astHasTypeParameters(ast)) {
        classResolver.isGeneric = true;
        typeParameters(resolver, ast, true, false);
    }

    if (type == BEHAVIOR_CLASS) {
        Ast* superclass = astGetChild(ast, childIndex);
        superclass = astGetChildInitSymtab(ast, childIndex);
        classResolver.superClass = superclass->token;
        resolveChild(resolver, ast, childIndex);
        childIndex++;

        if (tokensEqual(&ast->token, &resolver->rootClass)) {
            semanticError(resolver, "Cannot redeclare root class Object.");
        }
        else if (tokensEqual(&ast->token, &superclass->token)) {
            semanticError(resolver, "A class cannot inherit from itself.");
        }
        else if (superclass->attribute.isFunction) {
            semanticError(resolver, "A class cannot inherit from a callable type.");
        }
        else if (superclass->attribute.isClass) {
            semanticError(resolver, "A class cannot inherit from a metaclass type.");
        }
		else if (superclass->attribute.isUnion) {
			semanticError(resolver, "A class cannot inherit from a union type.");
		}

		if (!superclass->attribute.isUnion) {
			if (!classResolver.isAnonymous) bindSuperclassType(resolver, resolver->currentClass->name, superclass);
			else {
				ObjString* superclassName = createStringFromToken(resolver->vm, superclass->token);
				SymbolItem* item = symbolTableLookup(resolver->currentSymtab, superclassName);
				ast->type = item->type;
			}
		}
    }
    else ast->type = getNativeType(resolver->vm, "Trait class");

    Ast* traitList = astGetChildInitSymtab(ast, childIndex);
    if (astNumChild(traitList) > 0) {
        resolveChild(resolver, ast, childIndex);
        if (!classResolver.isAnonymous) bindTraitTypes(resolver, resolver->currentClass->name, traitList);
    }

    if (!classResolver.isAnonymous) {
        ObjString* shortName = createStringFromToken(resolver->vm, name);
        ObjString* fullName = concatenateString(resolver->vm, resolver->currentNamespace, shortName, ".");
        TypeInfo* typeInfo = typeTableGet(resolver->vm->typetab, fullName);
        insertUserDefinedTypeIntoModule(resolver->vm, resolver->vm->currentModule, typeInfo, false);
    }

    childIndex++;
    resolveChild(resolver, ast, childIndex);
    if (type != BEHAVIOR_TRAIT) resolveChild(resolver, ast, childIndex + 1);
    endScope(resolver);

    if (classResolver.isReified) {
        ast->attribute.isReified = true;
    }
    endClassResolver(resolver);
}

static void yield(Resolver* resolver, Ast* ast) {
    if (resolver->isTopLevel) {
        semanticError(resolver, "Cannot use 'yield' from top-level code.");
    }
    else if (resolver->currentFunction->attribute.isInitializer) {
        semanticError(resolver, "Cannot use 'yield' from an initializer.");
    }
    else if (resolver->currentFunction->attribute.isAsync) {
        semanticError(resolver, "Cannot use 'yield' from async functions/methods.");
    }

    if (astHasChild(ast)) {
        resolveChild(resolver, ast, 0);
    }
}

static void await(Resolver* resolver, Ast* ast) {
    if (resolver->isTopLevel) {
        resolver->currentFunction->attribute.isAsync = true;
    }
    else if (!resolver->currentFunction->attribute.isAsync) {
        semanticError(resolver, "Cannot use 'await' unless in top level code or inside async functions/methods.");
    }
    resolveChild(resolver, ast, 0);
}

static void resolveAnd(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
}

static void resolveArray(Resolver* resolver, Ast* ast) {
    if (astHasChild(ast)) {
        Ast* elements = astGetChildInitSymtab(ast, 0);
        
        for (int i = 0; i < elements->children->count; i++) {
            resolveChild(resolver, elements, i);
        }
    }
}

static void resolveAs(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
}

static void resolveAssign(Resolver* resolver, Ast* ast) {
    SymbolItem* item = getVariable(resolver, ast);
    if (item == NULL) return;
    else {
        checkMutability(resolver, item);
        if (item->category == SYMBOL_CATEGORY_UPVALUE) assignLocal(resolver, item);
        else if (item->state == SYMBOL_STATE_DECLARED) item->state = SYMBOL_STATE_DEFINED;
        else item->state = SYMBOL_STATE_MODIFIED;
        resolveChild(resolver, ast, 0);
    }
}

static void resolveAwait(Resolver* resolver, Ast* ast) {
    await(resolver, ast);
}

static void resolveBinary(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
}

static void resolveCall(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
}

static void resolveClass(Resolver* resolver, Ast* ast) {
    behavior(resolver, BEHAVIOR_CLASS, ast);
}

static void resolveDictionary(Resolver* resolver, Ast* ast) {
    uint8_t entryCount = 0;
    Ast* keys = astGetChildInitSymtab(ast, 0);
    Ast* values = astGetChildInitSymtab(ast, 1);

    while (entryCount < keys->children->count) {
        resolveChild(resolver, keys, entryCount);
        resolveChild(resolver, values, entryCount);
        entryCount++;
    }
}

static void resolveFunction(Resolver* resolver, Ast* ast) {
    function(resolver, ast, ast->attribute.isLambda, ast->attribute.isAsync);
}

static void resolveGrouping(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
}

static void resolveInterpolation(Resolver* resolver, Ast* ast) {
    Ast* exprs = astGetChildInitSymtab(ast, 0);
    int count = 0;

    while (count < exprs->children->count) {
        bool concatenate = false;
        bool isString = false;
        Ast* expr = astGetChildInitSymtab(exprs, count);

        if (expr->kind == AST_EXPR_LITERAL && expr->token.kind == TOKEN_KIND_STRING) {
            resolveChild(resolver, exprs, count);
            concatenate = true;
            isString = true;
            count++;
            if (count >= exprs->children->count) break;
        }

        resolveChild(resolver, exprs, count);
        count++;
    }
}

static void resolveInvoke(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
    if (astNumChild(ast) > 2) {
        resolveChild(resolver, ast, 2);
    }
	astHandleInitializer(resolver, ast);
}

static void resolveLiteral(Resolver* resolver, Ast* ast) {
    switch (ast->token.kind) {
        case TOKEN_KIND_NIL: 
            insertLiteralType(resolver, ast, "Nil");
            break;
        case TOKEN_KIND_TRUE:
        case TOKEN_KIND_FALSE:
            insertLiteralType(resolver, ast, "Bool");
            break;
        case TOKEN_KIND_INT:
            insertLiteralType(resolver, ast, "Int");
            break;
        case TOKEN_KIND_NUMBER:
            insertLiteralType(resolver, ast, "Float");
            break;
        case TOKEN_KIND_STRING:
            insertLiteralType(resolver, ast, "String");
            break;
        default:
            semanticError(resolver, "Invalid AST literal type.");
    }
}

static void resolveNil(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
}

static void resolveOr(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
}

static void resolveParam(Resolver* resolver, Ast* ast) {
    SymbolItem* item = declareVariable(resolver, ast, ast->attribute.isMutable);
    item->state = resolver->currentFunction->attribute.isLambda ? SYMBOL_STATE_ACCESSED : SYMBOL_STATE_DEFINED;
    insertParamType(resolver, ast, astHasChild(ast));
    
    if (ast->attribute.isVariadic) {
        resolver->currentFunction->attribute.isVariadic = true;
    }
}

static void resolvePropertyGet(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
}

static void resolvePropertySet(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
}

static void resolveSubscriptGet(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
}

static void resolveSubscriptSet(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
    resolveChild(resolver, ast, 2);
}

static void resolveSuperGet(Resolver* resolver, Ast* ast) {
    if (resolver->currentClass == NULL) {
        semanticError(resolver, "Cannot use 'super' outside of a class/trait.");
    }

    findThis(resolver);
    resolveChild(resolver, ast, 0);
	astHandleInitializer(resolver, ast);
}

static void resolveSuperInvoke(Resolver* resolver, Ast* ast) {
    if (resolver->currentClass == NULL) {
        semanticError(resolver, "Cannot use 'super' outside of a class/trait.");
    }
    findThis(resolver);
  
    resolveChild(resolver, ast, 0);
    if (astNumChild(ast) > 1) {
        resolveChild(resolver, ast, 1);
    }
    astHandleInitializer(resolver, ast);
}

static void resolveThis(Resolver* resolver, Ast* ast) {
    if (resolver->currentClass == NULL) {
        semanticError(resolver, "Cannot use 'this' outside of a class/trait.");
    }
    findThis(resolver);
}

static void resolveTrait(Resolver* resolver, Ast* ast) {
    behavior(resolver, BEHAVIOR_TRAIT, ast);
}

static void resolveType(Resolver* resolver, Ast* ast) {
    if (ast->attribute.isFunction) {
        resolveChild(resolver, ast, 0);
        resolveChild(resolver, ast, 1);
        insertCallableType(resolver, ast, ast->attribute.isAsync, ast->attribute.isGeneric, ast->attribute.isLambda, ast->attribute.isReified, ast->attribute.isVariadic, ast->attribute.isVoid);
    }
    else if (ast->attribute.isGeneric) {
        SymbolItem* item = symbolTableLookup(resolver->currentSymtab, createStringFromToken(resolver->vm, ast->token));
        if (item != NULL && item->isImported) item->state = SYMBOL_STATE_ACCESSED;
        resolveChild(resolver, ast, 0);
        Ast* typeParams = astGetChild(ast, 0);

        if (astHasInstantiatedTypeParameters(typeParams)) {
            insertGenericType(resolver, ast);
        }
        else {
            TypeInfo* baseType = getTypeForSymbol(resolver, ast->token, ast->attribute.isClass, true);
            if (baseType == NULL) return;
            if (strstr(baseType->fullName->chars, " class") != NULL) {
                baseType = typeTableGet(resolver->vm->typetab, getClassNameFromMetaclass(resolver->vm, baseType->fullName));
            }
            TypeInfoArray* formalTypeParams = getTypeParameters(baseType);

            for (int i = 0; i < typeParams->children->count; i++) {
                Ast* typeParam = astGetChild(typeParams, i);
                ObjString* typeParamName = createStringFromToken(resolver->vm, typeParam->token);
                if (typeParamName != formalTypeParams->elements[i]->shortName) {
                    insertGenericAliasType(resolver, ast);
                    return;
                }
            }
            ast->type = baseType;
        }
    }
    else if (ast->attribute.isUnion) {
        for (int i = 0; i < astNumChild(ast); i++) {
            resolveChild(resolver, ast, i);
        }
        insertUnionType(resolver, ast);
    }
    else {
        SymbolItem* item = symbolTableLookup(resolver->currentSymtab, createStringFromToken(resolver->vm, ast->token));
        if (item != NULL && item->category == SYMBOL_CATEGORY_PLACEHOLDER) {
            item->type = getNativeType(resolver->vm, "Type");
            if (item->state == SYMBOL_STATE_DEFINED) item->state = SYMBOL_STATE_ACCESSED;
            
            if (resolver->currentFunction->atBody) {
				reifyTypeParameters(resolver, item->token);
            }
        }
        ast->type = getTypeForSymbol(resolver, ast->token, ast->attribute.isClass, true);
    }
}

static void resolveUnary(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
}

static void resolveVariable(Resolver* resolver, Ast* ast) {
    SymbolItem* item = getVariable(resolver, ast);
    ObjString* name = createStringFromToken(resolver->vm, ast->token);

    if (item != NULL) {
        if (item->state == SYMBOL_STATE_DECLARED && !tokensEqual(&item->token, &resolver->currentFunction->name)) {
            semanticError(resolver, "Cannot use variable '%s' before it is defined.", name->chars);
        }
        else if (item->category == SYMBOL_CATEGORY_PLACEHOLDER) {
            reifyTypeParameters(resolver, item->token);
        }
    }
    else {
        if (resolver->currentFunction->hasRequired) {
            item = newSymbolItem(ast->token, SYMBOL_CATEGORY_GLOBAL, SYMBOL_STATE_ACCESSED);
            symbolTableSet(resolver->globalSymtab, name, item);
        }
        else {
            semanticError(resolver, "undefined variable '%s'.", name->chars);
        }
    }
}

static void resolveYield(Resolver* resolver, Ast* ast) {
    yield(resolver, ast);
}

static void resolveExpression(Resolver* resolver, Ast* ast) {
    switch (ast->kind) {
        case AST_EXPR_AND:
            resolveAnd(resolver, ast);
            break;
        case AST_EXPR_ARRAY:
            resolveArray(resolver, ast);
            break;
        case AST_EXPR_AS:
            resolveAs(resolver, ast);
            break;
        case AST_EXPR_ASSIGN:
            resolveAssign(resolver, ast);
            break;
        case AST_EXPR_AWAIT:
            resolveAwait(resolver, ast);
            break;
        case AST_EXPR_BINARY:
            resolveBinary(resolver, ast);
            break;
        case AST_EXPR_CALL:
            resolveCall(resolver, ast);
            break;
        case AST_EXPR_CLASS:
            resolveClass(resolver, ast);
            break;
        case AST_EXPR_DICTIONARY:
            resolveDictionary(resolver, ast);
            break;
        case AST_EXPR_FUNCTION:
            resolveFunction(resolver, ast);
            break;
        case AST_EXPR_GROUPING:
            resolveGrouping(resolver, ast);
            break;
        case AST_EXPR_INTERPOLATION:
            resolveInterpolation(resolver, ast);
            break;
        case AST_EXPR_INVOKE:
            resolveInvoke(resolver, ast);
            break;
        case AST_EXPR_LITERAL:
            resolveLiteral(resolver, ast);
            break;
        case AST_EXPR_NIL:
            resolveNil(resolver, ast);
            break;
        case AST_EXPR_OR:
            resolveOr(resolver, ast);
            break;
        case AST_EXPR_PARAM:
            resolveParam(resolver, ast);
            break;
        case AST_EXPR_PROPERTY_GET:
            resolvePropertyGet(resolver, ast);
            break;
        case AST_EXPR_PROPERTY_SET:
            resolvePropertySet(resolver, ast);
            break;
        case AST_EXPR_SUBSCRIPT_GET:
            resolveSubscriptGet(resolver, ast);
            break;
        case AST_EXPR_SUBSCRIPT_SET:
            resolveSubscriptSet(resolver, ast);
            break;
        case AST_EXPR_SUPER_GET:
            resolveSuperGet(resolver, ast);
            break;
        case AST_EXPR_SUPER_INVOKE:
            resolveSuperInvoke(resolver, ast);
            break;
        case AST_EXPR_THIS:
            resolveThis(resolver, ast);
            break;
        case AST_EXPR_TRAIT:
            resolveTrait(resolver, ast);
            break;
        case AST_EXPR_TYPE:
            resolveType(resolver, ast);
            break;
        case AST_EXPR_UNARY:
            resolveUnary(resolver, ast);
            break;
        case AST_EXPR_VARIABLE:
            resolveVariable(resolver, ast);
            break;
        case AST_EXPR_YIELD:
            resolveYield(resolver, ast);
            break;
        default:
            semanticError(resolver, "Invalid AST expression type.");
    }
}

static void resolverAwaitStatement(Resolver* resolver, Ast* ast) {
    await(resolver, ast);
}

static void resolveBlockStatement(Resolver* resolver, Ast* ast) {
    beginScope(resolver, ast, SYMBOL_SCOPE_BLOCK);
    block(resolver, ast);
    endScope(resolver);
}

static void resolveBreakStatement(Resolver* resolver, Ast* ast) {
    if (resolver->loopDepth == 0) {
        semanticError(resolver, "Cannot use 'break' outside of a loop.");
    }
}

static void resolveCaseStatement(Resolver* resolver, Ast* ast) {
    if (resolver->switchDepth == 0) {
        semanticError(resolver, "Cannot use 'case' outside of switch statement.");
    }
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
}

static void resolveCatchStatement(Resolver* resolver, Ast* ast) {
    beginScope(resolver, ast, SYMBOL_SCOPE_BLOCK);
    SymbolItem* exceptionTypeItem = symbolTableLookup(ast->symtab, createStringFromToken(resolver->vm, ast->token));
    if (exceptionTypeItem->state == SYMBOL_STATE_DEFINED) {
        exceptionTypeItem->state = SYMBOL_STATE_ACCESSED;
    }

    Ast* exceptionVar = astGetChildInitSymtab(ast, 0);
    SymbolItem* exceptionVarItem = declareVariable(resolver, exceptionVar, false);
    exceptionVarItem->state = SYMBOL_STATE_DEFINED;

    Ast* blk = astGetChildInitSymtab(ast, 1);
    block(resolver, blk);
    endScope(resolver);
}

static void resolveContinueStatement(Resolver* resolver, Ast* ast) {
    if (resolver->loopDepth == 0) {
        semanticError(resolver, "Cannot use 'continue' outside of a loop.");
    }
}

static void resolveDefaultStatement(Resolver* resolver, Ast* ast) {
    if (resolver->switchDepth == 0) {
        semanticError(resolver, "Cannot use 'default' outside of a switch statement.");
    }
    resolveChild(resolver, ast, 0);
}

static void resolveExpressionStatement(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
}

static void resolveFinallyStatement(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
}

static void resolveForStatement(Resolver* resolver, Ast* ast) {
    resolver->loopDepth++;
    beginScope(resolver, ast, SYMBOL_SCOPE_BLOCK);
    Ast* decl = astGetChildInitSymtab(ast, 0);

    for (int i = 0; i < decl->children->count; i++) {
        Ast* varDecl = astGetChildInitSymtab(decl, i);
        SymbolItem* item = declareVariable(resolver, varDecl, varDecl->attribute.isMutable);
        item->state = SYMBOL_STATE_DEFINED;
    }

    resolveChild(resolver, ast, 1);
    resolveChild(resolver, ast, 2);
    endScope(resolver);
    resolver->loopDepth--;
}

static void resolveIfStatement(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
    if (astNumChild(ast) > 2) {
        resolveChild(resolver, ast, 2);
    }
}

static void resolveRequireStatement(Resolver* resolver, Ast* ast) {
    resolver->currentFunction->hasRequired = true;
    resolveChild(resolver, ast, 0);
}

static void resolveReturnStatement(Resolver* resolver, Ast* ast) {
    if (resolver->isTopLevel) {
        semanticError(resolver, "Cannot use 'return' from top-level code.");
    }
    else if (astHasChild(ast)) {
        if (resolver->currentFunction->attribute.isInitializer) {
            semanticError(resolver, "Cannot return value from an initializer.");
        }
        else if (resolver->currentFunction->attribute.isVoid) {
            semanticError(resolver, "Cannot use 'return' from a void function/method.");
        }
        resolveChild(resolver, ast, 0);
    }
}

static void resolveSwitchStatement(Resolver* resolver, Ast* ast) {
    resolver->switchDepth++;
    resolveChild(resolver, ast, 0);
    Ast* caseList = astGetChildInitSymtab(ast, 1);

    for (int i = 0; i < caseList->children->count; i++) {
        resolveChild(resolver, caseList, i);
    }

    if (astNumChild(ast) > 2) {
        resolveChild(resolver, ast, 2);
    }
    resolver->switchDepth--;
}

static void resolveThrowStatement(Resolver* resolver, Ast* ast) {
    resolveChild(resolver, ast, 0);
}

static void resolveTryStatement(Resolver* resolver, Ast* ast) {
    resolver->tryDepth++;
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);

    if (astNumChild(ast) > 2) {
        resolveChild(resolver, ast, 2);
    }
    resolver->tryDepth--;
}

static void resolveUsingStatement(Resolver* resolver, Ast* ast) {
    if (!resolver->isTopLevel) {
        semanticError(resolver, "Can only use 'using' from top-level code.");
    }

    Ast* _namespace = astGetChildInitSymtab(ast, 0);
    int namespaceDepth = astNumChild(_namespace);
    uint8_t index = 0;

    for (int i = 0; i < namespaceDepth - 1; i++) {
        Ast* subNamespace = astGetChild(_namespace, i);
        subNamespace->symtab = _namespace->symtab;
        if (i == 0) insertSymbol(resolver, subNamespace->token, SYMBOL_CATEGORY_GLOBAL, SYMBOL_STATE_ACCESSED, NULL, false);
    }

    Ast* shortName = astLastChild(_namespace);
    ObjString* fullName = astCreateQualifiedName(resolver->vm, ast);
    TypeInfo* type = NULL;
    
    if (!isNativeNamespace(fullName)) {
        ObjString* filePath = locateSourceFileFromFullName(resolver->vm, fullName);
        if (sourceFileExists(filePath)) {
            bool result = loadModule(resolver->vm, filePath);
            if (!result) semanticError(resolver, "Failed to load module '%s'.", fullName->chars);
			else valueArrayWrite(resolver->vm, &resolver->vm->currentModule->dependencies, OBJ_VAL(filePath));
        }
        else {
            ObjString* directoryPath = locateSourceDirectoryFromFullName(resolver->vm, fullName);
            if (sourceDirectoryExists(directoryPath)) type = getNativeType(resolver->vm, "Namespace");
        }
    }

    if (type == NULL) {
        ObjString* metaclassName = getMetaclassNameFromClass(resolver->vm, fullName);
        type = typeTableGet(resolver->vm->typetab, metaclassName);
        if (type == NULL) type = getNativeType(resolver->vm, "Namespace");
    }

    if (astNumChild(ast) > 1) {
        Ast* alias = astGetChild(ast, 1);
        alias->symtab = _namespace->symtab;
        importSymbols(resolver, alias, fullName, type);
    }
    else {
        shortName->symtab = _namespace->symtab;
		importSymbols(resolver, shortName, fullName, type);
    }
}

static void resolveWhileStatement(Resolver* resolver, Ast* ast) {
    resolver->loopDepth++;
    resolveChild(resolver, ast, 0);
    resolveChild(resolver, ast, 1);
    resolver->loopDepth--;
}

static void resolveYieldStatement(Resolver* resolver, Ast* ast) {
    yield(resolver, ast);
}

static void resolveStatement(Resolver* resolver, Ast* ast) {
    switch (ast->kind) {
        case AST_STMT_AWAIT:
            resolverAwaitStatement(resolver, ast);
            break;
        case AST_STMT_BLOCK:
            resolveBlockStatement(resolver, ast);
            break;
        case AST_STMT_BREAK:
            resolveBreakStatement(resolver, ast);
            break;
        case AST_STMT_CASE:
            resolveCaseStatement(resolver, ast);
            break;
        case AST_STMT_CATCH:
            resolveCatchStatement(resolver, ast);
            break;
        case AST_STMT_CONTINUE:
            resolveContinueStatement(resolver, ast);
            break;
        case AST_STMT_DEFAULT:
            resolveDefaultStatement(resolver, ast);
            break;
        case AST_STMT_EXPRESSION:
            resolveExpressionStatement(resolver, ast);
            break;
        case AST_STMT_FINALLY:
            resolveFinallyStatement(resolver, ast);
            break;
        case AST_STMT_FOR:
            resolveForStatement(resolver, ast);
            break;
        case AST_STMT_IF:
            resolveIfStatement(resolver, ast);
            break;
        case AST_STMT_REQUIRE:
            resolveRequireStatement(resolver, ast);
            break;
        case AST_STMT_RETURN:
            resolveReturnStatement(resolver, ast);
            break;
        case AST_STMT_SWITCH:
            resolveSwitchStatement(resolver, ast);
            break;
        case AST_STMT_THROW:
            resolveThrowStatement(resolver, ast);
            break;
        case AST_STMT_TRY:
            resolveTryStatement(resolver, ast);
            break;
        case AST_STMT_USING:
            resolveUsingStatement(resolver, ast);
            break;
        case AST_STMT_WHILE:
            resolveWhileStatement(resolver, ast);
            break;
        case AST_STMT_YIELD:
            resolveYieldStatement(resolver, ast);
            break;
        default:
            semanticError(resolver, "Invalid AST statement type.");
    }
}

static void resolveClassDeclaration(Resolver* resolver, Ast* ast) {
    SymbolItem* item = declareVariable(resolver, ast, false);
    item->type = insertBehaviorType(resolver, ast, TYPE_CATEGORY_CLASS);
    item->state = SYMBOL_STATE_ACCESSED;
    resolveChild(resolver, ast, 0);

	Ast* _class = astGetChild(ast, 0);
    if (_class->attribute.isReified) {
		ObjString* className = getClassNameFromMetaclass(resolver->vm, item->type->fullName);
		BehaviorTypeInfo* classType = AS_BEHAVIOR_TYPE(typeTableGet(resolver->vm->typetab, className));
		classType->isReified = true;
    }
}

static void resolveFieldDeclaration(Resolver* resolver, Ast* ast) {
    int numChild = astNumChild(ast);
    for (int i = 0; i < numChild; i++) {
        resolveChild(resolver, ast, i);
    }

    bool hasInitializer = (ast->attribute.isTyped && numChild == 2) || (!ast->attribute.isTyped && numChild == 1);
    BehaviorTypeInfo* classType = AS_BEHAVIOR_TYPE(getTypeForSymbol(resolver, resolver->currentClass->name, false, false));
    if (ast->attribute.isClass) {
        ObjString* className = concatenateString(resolver->vm, classType->baseType.fullName, newStringPerma(resolver->vm, "class"), " ");
        classType = AS_BEHAVIOR_TYPE(typeTableGet(resolver->vm->typetab, className));
    }

    ObjString* name = createStringFromToken(resolver->vm, ast->token);
    TypeInfo* fieldTypeInfo = NULL;
    if (ast->attribute.isTyped) {
        Ast* fieldType = astGetChild(ast, 0);
        fieldTypeInfo = fieldType->type;
    }
    typeTableInsertField(classType->fields, name, fieldTypeInfo, ast->attribute.isMutable, hasInitializer);

    if (classType->superclassType != NULL) {
        BehaviorTypeInfo* superclass = AS_BEHAVIOR_TYPE(getInnerBaseType(classType->superclassType));
        TypeInfo* fieldSuperType = typeTableGet(superclass->fields, name);
        if (fieldSuperType != NULL) {
            semanticError(resolver, "Cannot redeclare inherited instance field %s from superclass.", name->chars);
        }
    }
}

static void resolveFunDeclaration(Resolver* resolver, Ast* ast) {
    SymbolItem* item = declareVariable(resolver, ast, false);
    item->type = getNativeType(resolver->vm, "Function");
    item->state = SYMBOL_STATE_ACCESSED;

    ObjString* name = createStringFromToken(resolver->vm, item->token);
    resolveChild(resolver, ast, 0);
    Ast* function = astGetChild(ast, 0);
    
    if (function->type != NULL && IS_CALLABLE_TYPE(function->type)) {
        item->type = function->type;
    }
}

static void resolveMethodDeclaration(Resolver* resolver, Ast* ast) {
    SymbolItem* item = declareVariable(resolver, ast, false);
    ObjString* name = createStringFromToken(resolver->vm, item->token);
    function(resolver, ast, false, ast->attribute.isAsync);
    item->state = SYMBOL_STATE_ACCESSED;

    if (!resolver->currentClass->isAnonymous) {
        BehaviorTypeInfo* _class = AS_BEHAVIOR_TYPE(getTypeForSymbol(resolver, resolver->currentClass->name, false, false));
        if (ast->attribute.isClass) {
            ObjString* metaclassName = getMetaclassNameFromClass(resolver->vm, _class->baseType.fullName);
            _class = AS_BEHAVIOR_TYPE(typeTableGet(resolver->vm->typetab, metaclassName));
        }

        MethodTypeInfo* methodType = typeTableInsertMethod(_class->methods, name, AS_CALLABLE_TYPE(ast->type), ast->attribute.isAsync, ast->attribute.isClass, ast->attribute.isInitializer);
        setCallableTypeAttributes(ast, methodType->declaredType);
	    item->type = (TypeInfo*)methodType;
    }
}

static void resolveNamespaceDeclaration(Resolver* resolver, Ast* ast) {
    if (!resolver->isTopLevel) {
        semanticError(resolver, "Namespace declaration must be at top-level.");
        return;
    }

    Ast* identifiers = astGetChildInitSymtab(ast, 0);
    Ast* identifier = astGetChildInitSymtab(identifiers, 0);
    insertSymbol(resolver, identifier->token, SYMBOL_CATEGORY_GLOBAL, SYMBOL_STATE_ACCESSED, NULL, false);
    resolver->currentNamespace = astCreateQualifiedName(resolver->vm, ast);
}

static void resolveTraitDeclaration(Resolver* resolver, Ast* ast) {
    SymbolItem* item = declareVariable(resolver, ast, false);
    item->type = insertBehaviorType(resolver, ast, TYPE_CATEGORY_TRAIT);
    item->state = SYMBOL_STATE_ACCESSED;
    resolveChild(resolver, ast, 0);

    Ast* trait = astGetChild(ast, 0);
    if (trait->attribute.isReified) {
        BehaviorTypeInfo* traitType = AS_BEHAVIOR_TYPE(item->type);
        traitType->isReified = true;
    }
}

static void resolveTypeDeclaration(Resolver* resolver, Ast* ast) {
    SymbolItem* item = declareVariable(resolver, ast, false);
    item->type = getNativeType(resolver->vm, "Type");
    item->state = SYMBOL_STATE_ACCESSED;
    
	beginScope(resolver, ast, SYMBOL_SCOPE_BLOCK);
    if (astHasTypeParameters(ast)) {
		typeParameters(resolver, ast, false, false);
    }

    resolveChild(resolver, ast, 0);
    insertAliasType(resolver, ast);
    endScope(resolver);
}

static void resolveVarDeclaration(Resolver* resolver, Ast* ast) {
    SymbolItem* item = declareVariable(resolver, ast, ast->attribute.isMutable);
    if (astHasChild(ast)) {
        resolveChild(resolver, ast, 0);
        SymbolItem* item = defineVariable(resolver, ast);
		Ast* child = astGetChild(ast, 0);
        item->type = child->type;
    }
    else if (!ast->attribute.isMutable) {
        semanticError(resolver, "Immutable variables must be initialized upon declaration.");
    }
}

static void resolveDeclaration(Resolver* resolver, Ast* ast) {
    switch (ast->kind) {
        case AST_DECL_CLASS:
            resolveClassDeclaration(resolver, ast);
            break;
        case AST_DECL_FIELD:
            resolveFieldDeclaration(resolver, ast);
            break;
        case AST_DECL_FUN:
            resolveFunDeclaration(resolver, ast);
            break;
        case AST_DECL_METHOD:
            resolveMethodDeclaration(resolver, ast);
            break;
        case AST_DECL_NAMESPACE:
            resolveNamespaceDeclaration(resolver, ast);
            break;
        case AST_DECL_TRAIT:
            resolveTraitDeclaration(resolver, ast);
            break;
        case AST_DECL_TYPE:
            resolveTypeDeclaration(resolver, ast);
            break;
        case AST_DECL_VAR:
            resolveVarDeclaration(resolver, ast);
            break;
        default:
            semanticError(resolver, "Invalid AST declaration type.");
    }
}

void resolveAst(Resolver* resolver, Ast* ast) {
    for (int i = 0; i < ast->children->count; i++) {
        resolveChild(resolver, ast, i);
    }
}

void resolveChild(Resolver* resolver, Ast* ast, int index) {
    Ast* child = astGetChild(ast, index);
    child->symtab = ast->symtab;
    resolver->currentToken = child->token;

    switch (child->category) {
        case AST_CATEGORY_SCRIPT:
        case AST_CATEGORY_OTHER:
            resolveAst(resolver, child);
            break;
        case AST_CATEGORY_EXPR:
            resolveExpression(resolver, child);
            break;
        case AST_CATEGORY_STMT:
            resolveStatement(resolver, child);
            break;
        case AST_CATEGORY_DECL:
            resolveDeclaration(resolver, child);
            break;
        default:
            semanticError(resolver, "Invalid AST category.");
    }
}

NameTable* resolve(Resolver* resolver, Ast* ast) {
    FunctionResolver functionResolver;
    initFunctionResolver(resolver, &functionResolver, syntheticToken("script"), 0);
    int symtabIndex = nextSymbolTableIndex(resolver);
    
    resolver->currentSymtab = newSymbolTable(symtabIndex, resolver->vm->symtab, SYMBOL_SCOPE_MODULE, 0);
    resolver->currentFunction->symtab = resolver->currentSymtab;
    resolver->globalSymtab = resolver->currentSymtab;
    resolver->rootSymtab = resolver->currentSymtab;

    ast->symtab = resolver->currentSymtab;
    resolveAst(resolver, ast);
    endFunctionResolver(resolver);

    checkUnusedImports(resolver, resolver->vm->config.flagUnusedImport);
    if (resolver->debugSymtab) {
        symbolTableOutput(resolver->rootSymtab);
        symbolTableOutput(resolver->vm->symtab);
    }
    return resolver->nametab;
}