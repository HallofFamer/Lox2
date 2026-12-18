#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assert.h"
#include "memory.h"
#include "native.h"
#include "string.h"
#include "../common/os.h"

#pragma warning(disable : 6305)

LOX_FUNCTION(assert) {
    ASSERT_ARG_COUNT("assert(expression, message)", 2);
    ASSERT_ARG_TYPE("assert(expression, message)", 1, String);
    if (isFalsey(args[0])) THROW_EXCEPTION(clox.std.lang.AssertionException, AS_CSTRING(args[1]));
    RETURN_NIL;
}

LOX_FUNCTION(clock) {
    ASSERT_ARG_COUNT("clock()", 0);
    RETURN_NUMBER((double)clock() / CLOCKS_PER_SEC);
}

LOX_FUNCTION(error){
    ASSERT_ARG_COUNT("error(message)", 1);
    ASSERT_ARG_TYPE("error(message)", 0, String);
    runtimeError(vm, AS_CSTRING(args[0]));
    exit(70);
    RETURN_NIL;
}

LOX_FUNCTION(gc) {
    ASSERT_ARG_COUNT("gc(generation)", 1);
    ASSERT_ARG_TYPE("gc(generation)", 0, Int);
    int generation = AS_INT(args[0]);
    ASSERT_INDEX_WITHIN_BOUNDS("gc(generation)", generation, 0, 2, 0);
    collectGarbage(vm, generation);
    RETURN_NIL;
}

LOX_FUNCTION(getenv) {
	ASSERT_ARG_COUNT("getenv(name)", 1);
	ASSERT_ARG_TYPE("getenv(name)", 0, String);
	const char* value = getenv(AS_CSTRING(args[0]));

    if (value != NULL) {
        RETURN_OBJ(newString(vm, value));
    }
    RETURN_NIL;
}

LOX_FUNCTION(print){
    ASSERT_ARG_COUNT("print(message)", 1);
    printValue(args[0]);
    RETURN_NIL;
}

LOX_FUNCTION(println){
    ASSERT_ARG_COUNT("println(message)", 1);
    printValue(args[0]);
    printf("\n");
    RETURN_NIL;
}

LOX_FUNCTION(read) {
    ASSERT_ARG_COUNT("read()", 0);
    uint64_t inputSize = 128;
    char* line = (char*)malloc(inputSize);
    ABORT_IFNULL(line, "Not enough memory to read line.");

    int c = EOF;
    uint64_t i = 0;
    while ((c = getchar()) != '\n' && c != EOF) {
        line[i++] = (char)c;
        if (inputSize == i + 1) {
            inputSize = GROW_CAPACITY(inputSize);
            char* newLine = realloc(line, inputSize);
            if (newLine == NULL) exit(1);
            line = newLine;
        }
    }

    line[i] = '\0';
    ObjString* input = newString(vm, line);
    free(line);
    RETURN_OBJ(input);
}

LOX_FUNCTION(setenv) {
    ASSERT_ARG_COUNT("setenv(name, value)", 2);
    ASSERT_ARG_TYPE("setenv(name, value)", 0, String);
    ASSERT_ARG_TYPE("setenv(name, value)", 1, String);
    const char* name = AS_CSTRING(args[0]);
    const char* value = AS_CSTRING(args[1]);

    if (_putenv_s(name, value) != 0) {
		THROW_EXCEPTION_FMT(clox.std.lang.UnsupportedOperationException, "Failed to set environment variable '%s'.", name);
    }
	RETURN_NIL;
}

static CallableTypeInfo* findCallableTypeInfoWithName(VM* vm, TypeInfo* returnType, int numParams, va_list* args) {
    char* callableName = bufferNewCString(UINT16_MAX);
    size_t length = 0;
    char* returnTypeName = returnType->fullName->chars;
    size_t returnTypeLength = returnType->fullName->length;

    memcpy(callableName, returnTypeName, returnTypeLength);
    length += returnTypeLength;
    memcpy(callableName + length, " fun(", 5);
    length += 5;

    if (numParams > 0) {
        for (int i = 0; i < numParams; i++) {
            if (i > 0) {
                callableName[length++] = ',';
                callableName[length++] = ' ';
            }

            TypeInfo* paramType = va_arg(*args, TypeInfo*);
            char* paramTypeName = paramType != NULL ? createTypeName(paramType, true) : "dynamic";
            size_t paramTypeLength = strlen(paramTypeName);
            memcpy(callableName + length, paramTypeName, paramTypeLength);
            length += paramTypeLength;
        }
    }
	else if (numParams < 0) {
        memcpy(callableName + length, "...", 3);
        length += 3;
		TypeInfo* paramType = va_arg(*args, TypeInfo*);

		char* paramTypeName = paramType != NULL ? createTypeName(paramType, true) : "dynamic";
		size_t paramTypeLength = strlen(paramTypeName);
		memcpy(callableName + length, paramTypeName, paramTypeLength);
		length += paramTypeLength;
	}

    callableName[length++] = ')';
    callableName[length] = '\0';
    ObjString* fullCallableName = takeStringPerma(vm, callableName, (int)length);
    TypeInfo* existingType = typeTableGet(vm->typetab, fullCallableName);

    if (existingType != NULL && IS_CALLABLE_TYPE(existingType)) {
        return AS_CALLABLE_TYPE(existingType);
    }
    return NULL;
}

static GenericTypeInfo* findGenericTypeInfoWithName(VM* vm, TypeInfo* rawType, int numParams, va_list* args) {
    char* genericName = bufferNewCString(UINT16_MAX);
    size_t length = 0;
    char* rawTypeName = rawType->fullName->chars;
    size_t rawTypeLength = rawType->fullName->length;

    memcpy(genericName, rawTypeName, rawTypeLength);
    length += rawTypeLength;
    genericName[length++] = '<';

    for (int i = 0; i < numParams; i++) {
        if (i > 0) {
            genericName[length++] = ',';
            genericName[length++] = ' ';
        }

        TypeInfo* paramType = va_arg(*args, TypeInfo*);
        char* paramTypeName = paramType != NULL ? createTypeName(paramType, true) : "dynamic";
        size_t paramTypeLength = strlen(paramTypeName);
        memcpy(genericName + length, paramTypeName, paramTypeLength);
        length += paramTypeLength;
    }

    genericName[length++] = '>';
    genericName[length] = '\0';
    ObjString* fullGenericName = takeStringPerma(vm, genericName, (int)length);
    TypeInfo* existingType = typeTableGet(vm->typetab, fullGenericName);

    if (existingType != NULL && IS_GENERIC_TYPE(existingType)) {
        return AS_GENERIC_TYPE(existingType);
    }
    return NULL;
}

static UnionTypeInfo* findUnionTypeInfoWithName(VM* vm, int numTypes, va_list* args) {
    char* unionName = bufferNewCString(UINT16_MAX);
    size_t length = 0;

    for (int i = 0; i < numTypes; i++) {
        if (i > 0) {
            unionName[length++] = ' ';
            unionName[length++] = '|';
            unionName[length++] = ' ';
        }

        TypeInfo* type = va_arg(*args, TypeInfo*);
        char* typeName = type != NULL ? createTypeName(type, true) : "dynamic";
        size_t typeLength = strlen(typeName);
        memcpy(unionName + length, typeName, typeLength);
        length += typeLength;
    }

    unionName[length] = '\0';
    ObjString* fullUnionName = takeStringPerma(vm, unionName, (int)length);
    TypeInfo* existingType = typeTableGet(vm->typetab, fullUnionName);
    
    if (existingType != NULL && IS_UNION_TYPE(existingType)) {
        return AS_UNION_TYPE(existingType);
    }
    return NULL;
}

ObjClass* defineNativeClass(VM* vm, const char* name) {
    ObjString* className = newStringPerma(vm, name);
    ObjClass* nativeClass = newClass(vm, className, OBJ_INSTANCE);
    nativeClass->isNative = true;
    nativeClass->obj.klass->isNative = true;

    push(vm, OBJ_VAL(nativeClass));
    tableSet(vm, &vm->classes, nativeClass->fullName, OBJ_VAL(nativeClass));
    tableSet(vm, &vm->currentNamespace->values, className, OBJ_VAL(nativeClass)); 
    pop(vm);
    return nativeClass;
}

ObjClass* defineNativeGenericClass(VM* vm, const char* name, int numParams, ...) {
	ObjClass* _class = defineNativeClass(vm, name);
	BehaviorTypeInfo* classType = AS_BEHAVIOR_TYPE(typeTableGet(vm->typetab, _class->fullName));
    va_list args;
    va_start(args, numParams);

    for (int i = 0; i < numParams; i++) {
        TypeInfo* formalType = va_arg(args, TypeInfo*);
        TypeInfoArrayAdd(classType->formalTypeParams, formalType);
    }
    va_end(args);
	return _class;
}

void defineNativeFunction(VM* vm, const char* name, int arity, bool isAsync, TypeInfo* returnType, NativeFunction function, ...) {
    ObjString* functionName = newStringPerma(vm, name);
    ObjNativeFunction* nativeFunction = newNativeFunction(vm, functionName, arity, isAsync, function);
    push(vm, OBJ_VAL(nativeFunction));
    tableSet(vm, &vm->rootNamespace->values, functionName, OBJ_VAL(nativeFunction));
    pop(vm);

    va_list args;
    if (arity > 0) va_start(args, function);
    CallableTypeInfo* functionType = findCallableTypeInfoWithName(vm, returnType, arity, &args);
	if (arity > 0) va_end(args);

    SymbolItem* item = insertGlobalSymbolTable(vm, name, NULL);
    if (functionType == NULL) {
        functionType = newCallableTypeInfo(vm->typetab->count + 1, TYPE_CATEGORY_CALLABLE, functionName, returnType);
        functionType->attribute.isVoid = (returnType->category == TYPE_CATEGORY_VOID);

        va_start(args, function);
        for (int i = 0; i < arity; i++) {
            TypeInfo* paramType = va_arg(args, TypeInfo*);
            TypeInfoArrayAdd(functionType->paramTypes, paramType);
        }
        va_end(args);

        char* shortName = createTypeName((TypeInfo*)functionType, false);
        char* fullName = createTypeName((TypeInfo*)functionType, true);
        functionType->baseType.shortName = takeStringPerma(vm, shortName, (int)strlen(shortName));
        functionType->baseType.fullName = takeStringPerma(vm, fullName, (int)strlen(fullName));
        typeTableSet(vm->typetab, functionType->baseType.fullName, (TypeInfo*)functionType);
    }

    item->type = (TypeInfo*)functionType;   
}

void defineNativeField(VM* vm, ObjClass* klass, const char* name, TypeInfo* type, bool isMutable, Value defaultValue) {
    ObjString* fieldName = newStringPerma(vm, name);
    BehaviorTypeInfo* behaviorType = AS_BEHAVIOR_TYPE(typeTableGet(vm->typetab, klass->fullName));
    FieldTypeInfo* fieldType = typeTableInsertField(behaviorType->fields, fieldName, type, isMutable, !IS_NIL(defaultValue));

    if (klass->classType == OBJ_INSTANCE || klass->classType == OBJ_CLASS) {
        klass->defaultShapeID = createShapeFromParent(vm, klass->defaultShapeID, fieldName);
    }
	PROCESS_WRITE_BARRIER((Obj*)klass, defaultValue);
    valueArrayWrite(vm, &klass->defaultInstanceFields, defaultValue);

    if (klass->behaviorType == BEHAVIOR_METACLASS) {
        Value value;
        tableGet(&vm->classes, subString(vm, klass->fullName, 0, klass->fullName->length - 7), &value);
        klass = AS_CLASS(value);

        PROCESS_WRITE_BARRIER((Obj*)klass, defaultValue);
        valueArrayWrite(vm, &klass->fields, defaultValue);
        idMapSet(vm, &klass->indexes, fieldName, klass->fields.count - 1);
    }
}

void defineNativeMethod(VM* vm, ObjClass* klass, const char* name, int arity, bool isAsync, NativeMethod method, ...) {
    ObjString* methodName = newStringPerma(vm, name);
    ObjNativeMethod* nativeMethod = newNativeMethod(vm, klass, methodName, arity, isAsync, method);
    push(vm, OBJ_VAL(nativeMethod));
    tableSet(vm, &klass->methods, methodName, OBJ_VAL(nativeMethod));
    pop(vm);

    va_list args;
    va_start(args, method);
    BehaviorTypeInfo* behaviorType = AS_BEHAVIOR_TYPE(typeTableGet(vm->typetab, klass->fullName));
	MethodTypeInfo* methodType = NULL;
    TypeInfo* returnType = va_arg(args, TypeInfo*);

    bool isClass = (klass->behaviorType == BEHAVIOR_METACLASS);
    bool isInitializer = (strcmp(name, "__init__") == 0);
    CallableTypeInfo* declaredType = findCallableTypeInfoWithName(vm, returnType, arity, &args);
    va_end(args);

    if (declaredType == NULL) {
        va_start(args, method);
        returnType = va_arg(args, TypeInfo*);
        methodType = newMethodTypeInfo(behaviorType->methods->count + 1, methodName, returnType, isAsync, isClass, isInitializer);
        declaredType = methodType->declaredType;
        declaredType->attribute.isVoid = (returnType->category == TYPE_CATEGORY_VOID);

        if (arity < 0) {
            declaredType->attribute.isVariadic = true;
            TypeInfo* paramType = va_arg(args, TypeInfo*);
            TypeInfoArrayAdd(declaredType->paramTypes, paramType);
        }
        else {
            for (int i = 0; i < arity; i++) {
                TypeInfo* paramType = va_arg(args, TypeInfo*);
                TypeInfoArrayAdd(declaredType->paramTypes, paramType);
            }
        }

        va_end(args);
        char* shortName = createTypeName((TypeInfo*)declaredType, false);
        char* fullName = createTypeName((TypeInfo*)declaredType, true);
        declaredType->baseType.shortName = takeStringPerma(vm, shortName, (int)strlen(shortName));
        declaredType->baseType.fullName = takeStringPerma(vm, fullName, (int)strlen(fullName));
		typeTableSet(vm->typetab, declaredType->baseType.fullName, (TypeInfo*)declaredType);
    }
    else {
		methodType = newMethodTypeInfoWithDeclaredType(behaviorType->methods->count + 1, methodName, declaredType, isAsync, isClass, isInitializer);
    }

    typeTableSet(behaviorType->methods, methodName, (TypeInfo*)methodType);
    if (isInitializer && behaviorType->isReified) {
        nativeMethod->arity += behaviorType->formalTypeParams->count;
    }
}

void defineNativeInterceptor(VM* vm, ObjClass* klass, InterceptorType type, int arity, NativeMethod method, ...) {
    switch (type) {
        case INTERCEPTOR_INIT:
            defineNativeMethod(vm, klass, "__init__", arity, false, method, NATIVE_TYPE(Object));
            break;
        case INTERCEPTOR_BEFORE_GET:
            defineNativeMethod(vm, klass, "__beforeGet__", 1, false, method, NATIVE_TYPE(Object));
            break;
        case INTERCEPTOR_AFTER_GET:
            defineNativeMethod(vm, klass, "__afterGet__", 2, false, method, NATIVE_TYPE(Object));
            break;
        case INTERCEPTOR_BEFORE_SET:
            defineNativeMethod(vm, klass, "__beforeSet__", 2, false, method, NATIVE_TYPE(Object));
            break;
        case INTERCEPTOR_AFTER_SET: 
            defineNativeMethod(vm, klass, "__afterSet__", 2, false, method, NATIVE_TYPE(Object));
            break;
        case INTERCEPTOR_ON_INVOKE:
            defineNativeMethod(vm, klass, "__onInvoke__", 2, false, method, NATIVE_TYPE(Object));
            break;
        case INTERCEPTOR_ON_RETURN:
            defineNativeMethod(vm, klass, "__onReturn__", 2, false, method, NATIVE_TYPE(Object));
            break;
        case INTERCEPTOR_ON_THROW:
            defineNativeMethod(vm, klass, "__onThrow__", 2, false, method, NATIVE_TYPE(Object));
            break;
        case INTERCEPTOR_ON_YIELD:
            defineNativeMethod(vm, klass, "__onYield__", 2, false, method, NATIVE_TYPE(Object));
            break;
        case INTERCEPTOR_ON_AWAIT:
            defineNativeMethod(vm, klass, "__onAwait__", 2, false, method, NATIVE_TYPE(Object));
            break;
        case INTERCEPTOR_UNDEFINED_GET:
            defineNativeMethod(vm, klass, "__undefinedGet__", 1, false, method, NATIVE_TYPE(Object));
            break;
        case INTERCEPTOR_UNDEFINED_INVOKE:
            defineNativeMethod(vm, klass, "__undefinedInvoke__", 2, false, method, NATIVE_TYPE(Object));
            break;
        default: 
            runtimeError(vm, "Unknown interceptor type %d.", type);
            exit(70);
    }
    SET_CLASS_INTERCEPTOR(klass, type);
}

ObjClass* defineNativeTrait(VM* vm, const char* name) {
    ObjString* traitName = newStringPerma(vm, name);
    ObjClass* nativeTrait = createTrait(vm, traitName);
    nativeTrait->isNative = true;

    push(vm, OBJ_VAL(nativeTrait));
    tableSet(vm, &vm->classes, nativeTrait->fullName, OBJ_VAL(nativeTrait));
    tableSet(vm, &vm->currentNamespace->values, traitName, OBJ_VAL(nativeTrait));
    
    pop(vm);
    typeTableInsertBehavior(vm->typetab, TYPE_CATEGORY_TRAIT, traitName, nativeTrait->fullName, NULL);
    return nativeTrait;
}

ObjClass* defineNativeGenericTrait(VM* vm, const char* name, int numParams, ...) {
	ObjClass* trait = defineNativeTrait(vm, name);
    BehaviorTypeInfo* traitName = AS_BEHAVIOR_TYPE(typeTableGet(vm->typetab, trait->fullName));
    va_list args;
    va_start(args, numParams);

    for (int i = 0; i < numParams; i++) {
        TypeInfo* formalType = va_arg(args, TypeInfo*);
        TypeInfoArrayAdd(traitName->formalTypeParams, formalType);
    }
    va_end(args);
    return trait;
}

ObjNamespace* defineNativeNamespace(VM* vm, const char* name, ObjNamespace* enclosing) {
    ObjString* shortName = newStringPerma(vm, name);
    push(vm, OBJ_VAL(shortName));
    ObjNamespace* nativeNamespace = newNamespace(vm, shortName, enclosing);
    
    push(vm, OBJ_VAL(nativeNamespace));
    tableSet(vm, &vm->namespaces, nativeNamespace->fullName, OBJ_VAL(nativeNamespace));
    tableSet(vm, &enclosing->values, nativeNamespace->shortName, OBJ_VAL(nativeNamespace));
    
    pop(vm);
    pop(vm);
    return nativeNamespace;
}

ObjClass* defineNativeException(VM* vm, const char* name, ObjClass* superClass) {
    ObjClass* exceptionClass = defineNativeClass(vm, name);
    bindSuperclass(vm, exceptionClass, superClass);
    return exceptionClass;
}

TypeInfo* defineCallableTypeInfoWithName(VM* vm, TypeCategory category, ObjString* name, TypeInfo* returnType, int numParams, ...) {
    va_list args;
    if (numParams > 0) va_start(args, numParams);
    CallableTypeInfo* existingCallableType = findCallableTypeInfoWithName(vm, returnType, numParams, &args);
    if (numParams > 0) va_end(args);

    if (existingCallableType != NULL) {
        return (TypeInfo*)existingCallableType;
    }
    CallableTypeInfo* callableType = newCallableTypeInfo(vm->typetab->count + 1, category, name, returnType);

    if (numParams > 0) {
        va_start(args, numParams);
        for (int i = 0; i < numParams; i++) {
            TypeInfo* paramType = va_arg(args, TypeInfo*);
            TypeInfoArrayAdd(callableType->paramTypes, paramType);
        }
        va_end(args);
    }

    char* shortName = createTypeName((TypeInfo*)callableType, false);
	char* fullName = createTypeName((TypeInfo*)callableType, true);
    callableType->baseType.shortName = takeStringPerma(vm, shortName, (int)strlen(shortName));
	callableType->baseType.fullName = takeStringPerma(vm, fullName, (int)strlen(fullName));
    typeTableSet(vm->typetab, callableType->baseType.fullName, (TypeInfo*)callableType);
    return (TypeInfo*)callableType;
}

TypeInfo* defineGenericTypeInfoWithName(VM* vm, ObjString* name, TypeInfo* rawType, int numParams, ...) {
    if (numParams > UINT4_MAX) {
        runtimeError(vm, "Cannot define generic type '%s' with more than %d type parameters.", name->chars, UINT4_MAX);
        exit(70);
    }
    
    va_list args;
	va_start(args, numParams);
	GenericTypeInfo* existingGenericType = findGenericTypeInfoWithName(vm, rawType, numParams, &args);
	va_end(args);

    if (existingGenericType != NULL) {
        return (TypeInfo*)existingGenericType;
    }
    GenericTypeInfo* genericType = newGenericTypeInfo(vm->typetab->count + 1, name, name, rawType);
	va_start(args, numParams);

    for (int i = 0; i < numParams; i++) {
        TypeInfo* paramType = va_arg(args, TypeInfo*);
        TypeInfoArrayAdd(genericType->actualTypeParams, paramType);
    }
    va_end(args);

    char* shortName = createTypeName((TypeInfo*)genericType, false);
    char* fullName = createTypeName((TypeInfo*)genericType, true);
    genericType->baseType.shortName = takeStringPerma(vm, shortName, (int)strlen(shortName));
    genericType->baseType.fullName = takeStringPerma(vm, fullName, (int)strlen(fullName));
	typeTableSet(vm->typetab, genericType->baseType.fullName, (TypeInfo*)genericType);
    return (TypeInfo*)genericType;
}

TypeInfo* defineUnionTypeInfoWithName(VM* vm, ObjString* name, int numTypes, ...) {
    if (numTypes > UINT4_MAX) {
        runtimeError(vm, "Cannot define union type '%s' with more than %d member types.", name->chars, UINT4_MAX);
        exit(70);
    }

    va_list args;
    va_start(args, numTypes);
    UnionTypeInfo* existingUnionType = findUnionTypeInfoWithName(vm, numTypes, &args);
    va_end(args);

    if (existingUnionType != NULL) {
        return (TypeInfo*)existingUnionType;
    }
    UnionTypeInfo* unionType = newUnionTypeInfo(vm->typetab->count + 1, name, name);
    va_start(args, numTypes);

    for (int i = 0; i < numTypes; i++) {
        TypeInfo* type = va_arg(args, TypeInfo*);
        TypeInfoArrayAdd(unionType->memberTypes, type);
    }
    va_end(args);

    char* shortName = createTypeName((TypeInfo*)unionType, false);
    char* fullName = createTypeName((TypeInfo*)unionType, true);
    unionType->baseType.shortName = takeStringPerma(vm, shortName, (int)strlen(shortName));
    unionType->baseType.fullName = takeStringPerma(vm, fullName, (int)strlen(fullName));
    typeTableSet(vm->typetab, unionType->baseType.fullName, (TypeInfo*)unionType);
    return (TypeInfo*)unionType;
}

TypeInfo* declareNativeTypeParameter(VM* vm, const char* shortName) {
	ObjString* name = newStringPerma(vm, shortName);
	TypeInfo* placeholderType = typeTableGet(vm->typetab, name);
    if (placeholderType == NULL) {
        placeholderType = newPlaceholderTypeInfo(-1, name);
        typeTableSet(vm->typetab, name, placeholderType);
    }
	return placeholderType;
}

ObjClass* getNativeClass(VM* vm, const char* fullName) {
    Value klass;
    tableGet(&vm->classes, newStringPerma(vm, fullName), &klass);
    if (!IS_CLASS(klass)) {
        runtimeError(vm, "Class '%s' is undefined.", fullName);
        exit(70);
    }
    return AS_CLASS(klass);
}

ObjNativeFunction* getNativeFunction(VM* vm, const char* name) {
    Value function;
    tableGet(&vm->rootNamespace->values, newStringPerma(vm, name), &function);
    if (!IS_NATIVE_FUNCTION(function)) {
        runtimeError(vm, "Native function '%s' is undefined.", name);
        exit(70);
    }
    return AS_NATIVE_FUNCTION(function);
}

ObjNativeMethod* getNativeMethod(VM* vm, ObjClass* klass, const char* name) {
    Value method;
    tableGet(&klass->methods, newStringPerma(vm, name), &method);
    if (!IS_NATIVE_METHOD(method)) {
        runtimeError(vm, "Native method '%s::%s' is undefined.", klass->name->chars, name);
        exit(70);
    }
    return AS_NATIVE_METHOD(method);
}

ObjNamespace* getNativeNamespace(VM* vm, const char* name) {
    Value namespace;
    tableGet(&vm->namespaces, newStringPerma(vm, name), &namespace);
    if (!IS_NAMESPACE(namespace)) {
        runtimeError(vm, "Namespace '%s' is undefined.", name);
        exit(70);
    }
    return AS_NAMESPACE(namespace);
}

TypeInfo* getNativeType(VM* vm, const char* name) {
    if (name == NULL || strcmp(name, "dynamic") == 0) return NULL;
    ObjString* shortName = newStringPerma(vm, name);
    TypeInfo* type = typeTableGet(vm->typetab, shortName);

    if (type == NULL) {
        ObjString* fullName = concatenateString(vm, vm->currentNamespace->fullName, shortName, ".");
        type = typeTableGet(vm->typetab, fullName);

        if (type == NULL) {
            fullName = concatenateString(vm, vm->langNamespace->fullName, shortName, ".");
            type = typeTableGet(vm->typetab, fullName);

            if (type == NULL) {
                runtimeError(vm, "Type '%s' is undefined.", name);
                exit(70);
            }
        }
    }
    return type;
}

SymbolItem* insertGlobalSymbolTable(VM* vm, const char* symbolName, const char* typeName) {
    TypeInfo* type = (typeName != NULL) ? getNativeType(vm, typeName) : NULL;
    ObjString* symbol = newStringPerma(vm, symbolName);
    SymbolItem* item = newSymbolItemWithType(syntheticToken(symbolName), SYMBOL_CATEGORY_GLOBAL, SYMBOL_STATE_ACCESSED, type);
    symbolTableSet(vm->symtab, symbol, item);
    return item;
}

void loadSourceFile(VM* vm, const char* filePath) {
    char* source = readFile(filePath);
    interpret(vm, source);
    free(source);
}

void registerNativeFunctions(VM* vm){
    DEF_FUNCTION(assert, NATIVE_TYPE(void), 2, NATIVE_TYPE(Object), NATIVE_TYPE(String));
    DEF_FUNCTION(clock, NATIVE_TYPE(Number), 0);
    DEF_FUNCTION(error, NATIVE_TYPE(void), 1, NATIVE_TYPE(String));
    DEF_FUNCTION(gc, NATIVE_TYPE(void), 1, NATIVE_TYPE(Int));
	DEF_FUNCTION(getenv, NATIVE_TYPE(String), 1, NATIVE_TYPE(String));
    DEF_FUNCTION(print, NATIVE_TYPE(void), 1, NATIVE_TYPE(Object));
    DEF_FUNCTION(println, NATIVE_TYPE(void), 1, NATIVE_TYPE(Object));
    DEF_FUNCTION(read, NATIVE_TYPE(String), 0);
	DEF_FUNCTION(setenv, NATIVE_TYPE(void), 2, NATIVE_TYPE(String), NATIVE_TYPE(String));
}