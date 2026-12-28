#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "util.h"
#include "../common/os.h"
#include "../inc/pcg.h"
#include "../inc/regex.h"
#include "../inc/uuid4.h"
#include "../vm/assert.h"
#include "../vm/date.h"
#include "../vm/native.h"
#include "../vm/object.h"
#include "../vm/string.h"
#include "../vm/value.h"
#include "../vm/vm.h"

static bool uuidCheckChar(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}

static bool uuidCheckSubString(ObjString* uuid, int start, int end) {
    for (int i = start; i < end; i++) {
        if (!uuidCheckChar(uuid->chars[i])) return false;
    }
    return true;
}

static bool uuidCheckString(ObjString* uuid) {
    if (uuid->length != UUID4_LEN - 1) return false;
    if(!uuidCheckSubString(uuid, 0, 8)) return false;
    
    if (uuid->chars[8] != '-') return false;
    if(!uuidCheckSubString(uuid, 9, 13)) return false;

    if (uuid->chars[13] != '-' || uuid->chars[14] != '4') return false;
    if(!uuidCheckSubString(uuid, 15, 18)) return false;

    if (uuid->chars[18] != '-') return false;
    if (uuid->chars[19] != '8' && uuid->chars[19] != '9' && uuid->chars[19] != 'a' && uuid->chars[19] != 'b') return false;
    if(!uuidCheckSubString(uuid, 20, 23)) return false;

    if (uuid->chars[23] != '-') return false;
    if (!uuidCheckSubString(uuid, 24, 36)) return false;
    return true;
}

LOX_METHOD(Date, __init__) {
    ASSERT_ARG_COUNT("Date::__init__(year, month, day)", 3);
    ASSERT_ARG_TYPE("Date::__init__(year, month, day)", 0, Int);
    ASSERT_ARG_TYPE("Date::__init__(year, month, day)", 1, Int);
    ASSERT_ARG_TYPE("Date::__init__(year, month, day)", 2, Int);

    ObjInstance* self = AS_INSTANCE(receiver);
    setObjField(vm, self, "year", args[0]);
    setObjField(vm, self, "month", args[1]);
    setObjField(vm, self, "day", args[2]);
    RETURN_OBJ(receiver);
}

LOX_METHOD(Date, compareTo) {
    ASSERT_ARG_COUNT("Date::compareTo(date)", 1);
    ASSERT_ARG_INSTANCE_OF("Date::compareTo(date)", 0, clox.std.util.Date);
    double timestamp = dateObjGetTimestamp(vm, AS_INSTANCE(receiver));
    double timestamp2 = dateObjGetTimestamp(vm, AS_INSTANCE(args[0]));
    
    if (timestamp > timestamp2) RETURN_INT(1);
    else if (timestamp < timestamp2) RETURN_INT(-1);
    else RETURN_INT(0);
}

LOX_METHOD(Date, diff) {
    ASSERT_ARG_COUNT("Date::diff(date)", 1);
    ASSERT_ARG_INSTANCE_OF("Date::diff(date)", 0, clox.std.util.Date);
    double timestamp = dateObjGetTimestamp(vm, AS_INSTANCE(receiver));
    double timestamp2 = dateObjGetTimestamp(vm, AS_INSTANCE(args[0]));
    RETURN_NUMBER(timestamp - timestamp2);
}

LOX_METHOD(Date, getTimestamp) {
    ASSERT_ARG_COUNT("Date::getTimestamp()", 0);
    RETURN_NUMBER(dateObjGetTimestamp(vm, AS_INSTANCE(receiver)));
}

LOX_METHOD(Date, toDateTime) {
    ASSERT_ARG_COUNT("Date::toDateTime()", 0);
    ObjInstance* self = AS_INSTANCE(receiver);
    ObjClass* dateTimeClass = getNativeClass(vm, "clox.std.util.DateTime");
    ObjInstance* dateTime = newInstance(vm, dateTimeClass);
    
    push(vm, OBJ_VAL(dateTime));
    copyObjField(vm, self, dateTime, "year");
    copyObjField(vm, self, dateTime, "month");
    copyObjField(vm, self, dateTime, "day");
    
    setObjField(vm, dateTime, "hour", INT_VAL(0));
    setObjField(vm, dateTime, "minute", INT_VAL(0));
    setObjField(vm, dateTime, "second", INT_VAL(0));     
    pop(vm);
    RETURN_OBJ(dateTime);
}

LOX_METHOD(Date, toString) {
    ASSERT_ARG_COUNT("Date::toString()", 0);
    ObjInstance* self = AS_INSTANCE(receiver);
    Value year = getObjField(vm, self, "year");
    Value month = getObjField(vm, self, "month");
    Value day = getObjField(vm, self, "day");
    RETURN_STRING_FMT("%d-%02d-%02d", AS_INT(year), AS_INT(month), AS_INT(day));
}

LOX_METHOD(Date, __equal__) { 
    ASSERT_ARG_COUNT("Date::==(date)", 1);
    if (!isObjInstanceOf(vm, args[0], getNativeClass(vm, "clox.std.util.Date"))) RETURN_FALSE;
    double timestamp = dateObjGetTimestamp(vm, AS_INSTANCE(receiver));
    double timestamp2 = dateObjGetTimestamp(vm, AS_INSTANCE(args[0]));
    RETURN_BOOL(timestamp == timestamp2);
}

LOX_METHOD(Date, __greater__) { 
    ASSERT_ARG_COUNT("Date::>(date)", 1);
    ASSERT_ARG_INSTANCE_OF("Date::>(date)", 0, clox.std.util.Date);
    double timestamp = dateObjGetTimestamp(vm, AS_INSTANCE(receiver));
    double timestamp2 = dateObjGetTimestamp(vm, AS_INSTANCE(args[0]));
    RETURN_BOOL(timestamp > timestamp2);
}

LOX_METHOD(Date, __less__) {
    ASSERT_ARG_COUNT("Date::<(date)", 1);
    ASSERT_ARG_INSTANCE_OF("Date::<(date)", 0, clox.std.util.Date);
    double timestamp = dateObjGetTimestamp(vm, AS_INSTANCE(receiver));
    double timestamp2 = dateObjGetTimestamp(vm, AS_INSTANCE(args[0]));
    RETURN_BOOL(timestamp < timestamp2);
}

LOX_METHOD(Date, __add__) {
    ASSERT_ARG_COUNT("Date::+(duration)", 1);
    ASSERT_ARG_INSTANCE_OF("Date::+(duration)", 0, clox.std.util.Duration);
    ObjInstance* self = AS_INSTANCE(receiver);
    
    double timestamp = dateObjGetTimestamp(vm, self) + durationTotalSeconds(vm, AS_INSTANCE(args[0]));
    ObjInstance* date = dateObjFromTimestamp(vm, self->obj.klass, timestamp);
    RETURN_OBJ(date);
}

LOX_METHOD(Date, __subtract__) {
    ASSERT_ARG_COUNT("Date::-(duration)", 1);
    ASSERT_ARG_INSTANCE_OF("Date::-(duration)", 0, clox.std.util.Duration);
    ObjInstance* self = AS_INSTANCE(receiver);
    
    double timestamp = dateObjGetTimestamp(vm, self) - durationTotalSeconds(vm, AS_INSTANCE(args[0]));
    ObjInstance* date = dateObjFromTimestamp(vm, self->obj.klass, timestamp);
    RETURN_OBJ(date);
}

LOX_METHOD(DateClass, fromTimestamp) {
    ASSERT_ARG_COUNT("Date class::fromTimestamp(timestamp)", 1);
    ASSERT_ARG_TYPE("Date class::fromTimestamp(timestamp)", 0, Number);
    RETURN_OBJ(dateObjFromTimestamp(vm, AS_CLASS(receiver), AS_NUMBER(args[0])));
}

LOX_METHOD(DateClass, parse) {
    ASSERT_ARG_COUNT("Date class::parse(dateString)", 1);
    ASSERT_ARG_TYPE("Date class::parse(dateString)", 0, String);
    ObjClass* self = AS_CLASS(receiver);
    ObjString* dateString = AS_STRING(args[0]);

    int year, month, day;
    if (sscanf_s(dateString->chars, "%d-%d-%d", &year, &month, &day) == 3) {
        ObjInstance* instance = newInstance(vm, self);
        push(vm, OBJ_VAL(instance));
        setObjField(vm, instance, "year", INT_VAL(year));
        setObjField(vm, instance, "month", INT_VAL(month));
        setObjField(vm, instance, "day", INT_VAL(day));
        pop(vm);
        RETURN_OBJ(instance);
    }
    else THROW_EXCEPTION(clox.std.util.DateFormatException, "Failed to parse Date from input string, please make sure the date has format YYYY-MM-DD.");
}

LOX_METHOD(DateTime, __init__) {
    ASSERT_ARG_COUNT("DateTime::__init__(year, month, day, hour, minute, second)", 6);
    ASSERT_ARG_TYPE("DateTime::__init__(year, month, day, hour, minute, second)", 0, Int);
    ASSERT_ARG_TYPE("DateTime::__init__(year, month, day, hour, minute, second)", 1, Int);
    ASSERT_ARG_TYPE("DateTime::__init__(year, month, day, hour, minute, second)", 2, Int);
    ASSERT_ARG_TYPE("DateTime::__init__(year, month, day, hour, minute, second)", 3, Int);
    ASSERT_ARG_TYPE("DateTime::__init__(year, month, day, hour, minute, second)", 4, Int);
    ASSERT_ARG_TYPE("DateTime::__init__(year, month, day, hour, minute, second)", 5, Int);

    ObjInstance* self = AS_INSTANCE(receiver);
    setObjField(vm, self, "year", args[0]);
    setObjField(vm, self, "month", args[1]);
    setObjField(vm, self, "day", args[2]);
    setObjField(vm, self, "hour", args[3]);
    setObjField(vm, self, "minute", args[4]);
    setObjField(vm, self, "second", args[5]);
    RETURN_OBJ(receiver);
}

LOX_METHOD(DateTime, compareTo) {
    ASSERT_ARG_COUNT("DateTime::compareTo(dateTime)", 1);
    ASSERT_ARG_INSTANCE_OF("DateTime::compareTo(dateTime)", 0, clox.std.util.Date);
    double timestamp = dateTimeObjGetTimestamp(vm, AS_INSTANCE(receiver));
    double timestamp2 = dateTimeObjGetTimestamp(vm, AS_INSTANCE(args[0]));

    if (timestamp > timestamp2) RETURN_INT(1);
    else if (timestamp < timestamp2) RETURN_INT(-1);
    else RETURN_INT(0);
}

LOX_METHOD(DateTime, diff) {
    ASSERT_ARG_COUNT("DateTime::diff(dateTime)", 1);
    ASSERT_ARG_INSTANCE_OF("DateTime::diff(dateTime)", 0, clox.std.util.Date);
    ObjClass* dateTimeClass = getNativeClass(vm, "clox.std.util.DateTime");
    ObjInstance* dateTime = AS_INSTANCE(args[0]);

    double timestamp = dateTimeObjGetTimestamp(vm, AS_INSTANCE(receiver));
    double timestamp2 = isObjInstanceOf(vm, args[0], dateTimeClass) ? dateTimeObjGetTimestamp(vm, dateTime) : dateObjGetTimestamp(vm, dateTime);
    RETURN_NUMBER(timestamp - timestamp2);
}

LOX_METHOD(DateTime, getTimestamp) {
    ASSERT_ARG_COUNT("DateTime::getTimestamp()", 0);
    RETURN_NUMBER(dateTimeObjGetTimestamp(vm, AS_INSTANCE(receiver)));
}

LOX_METHOD(DateTime, toDate) {
    ASSERT_ARG_COUNT("DateTime::toDate()", 0);
    ObjInstance* self = AS_INSTANCE(receiver);
    ObjInstance* date = newInstance(vm, getNativeClass(vm, "clox.std.util.Date"));
    
    push(vm, OBJ_VAL(date)); 
    copyObjField(vm, self, date, "year");
    copyObjField(vm, self, date, "month");
    copyObjField(vm, self, date, "day");

    pop(vm);
    RETURN_OBJ(date);
}

LOX_METHOD(DateTime, toString) {
    ASSERT_ARG_COUNT("DateTime::toString()", 0);
    ObjInstance* self = AS_INSTANCE(receiver);
    Value year = getObjField(vm, self, "year");
    Value month = getObjField(vm, self, "month");
    Value day = getObjField(vm, self, "day");
    Value hour = getObjField(vm, self, "hour");
    Value minute = getObjField(vm, self, "minute");
    Value second = getObjField(vm, self, "second");
    RETURN_STRING_FMT("%d-%02d-%02d %02d:%02d:%02d", AS_INT(year), AS_INT(month), AS_INT(day), AS_INT(hour), AS_INT(minute), AS_INT(second));
}

LOX_METHOD(DateTime, __equal__) {
    ASSERT_ARG_COUNT("DateTime::==(dateTime)", 1);
	if (!isObjInstanceOf(vm, args[0], getNativeClass(vm, "clox.std.util.DateTime"))) RETURN_FALSE;
    double timestamp = dateTimeObjGetTimestamp(vm, AS_INSTANCE(receiver));
    double timestamp2 = dateTimeObjGetTimestamp(vm, AS_INSTANCE(args[0]));
    RETURN_BOOL(timestamp == timestamp2);
}

LOX_METHOD(DateTime, __greater__) {
    ASSERT_ARG_COUNT("DateTime::>(dateTime)", 1);
    ASSERT_ARG_INSTANCE_OF("DateTime::>(dateTime)", 0, clox.std.util.Date);
    ObjClass* dateTimeClass = getNativeClass(vm, "clox.std.util.DateTime");
    ObjInstance* dateTime = AS_INSTANCE(args[0]);

    double timestamp = dateTimeObjGetTimestamp(vm, AS_INSTANCE(receiver));
    double timestamp2 = isObjInstanceOf(vm, args[0], dateTimeClass) ? dateTimeObjGetTimestamp(vm, dateTime) : dateObjGetTimestamp(vm, dateTime);
    RETURN_BOOL(timestamp > timestamp2);
}

LOX_METHOD(DateTime, __less__) {
    ASSERT_ARG_COUNT("DateTime::<(dateTime)", 1);
    ASSERT_ARG_INSTANCE_OF("DateTime::<(dateTime)", 0, clox.std.util.DateTime);
    ObjClass* dateTimeClass = getNativeClass(vm, "clox.std.util.DateTime");
    ObjInstance* dateTime = AS_INSTANCE(args[0]);

    double timestamp = dateTimeObjGetTimestamp(vm, AS_INSTANCE(receiver));
    double timestamp2 = isObjInstanceOf(vm, args[0], dateTimeClass) ? dateTimeObjGetTimestamp(vm, dateTime) : dateObjGetTimestamp(vm, dateTime);
    RETURN_BOOL(timestamp < timestamp2);
}

LOX_METHOD(DateTime, __add__) {
    ASSERT_ARG_COUNT("DateTime::+(duration)", 1);
    ASSERT_ARG_INSTANCE_OF("DateTime::+(duration)", 0, clox.std.util.Duration);
    ObjInstance* self = AS_INSTANCE(receiver);

    double timestamp = dateTimeObjGetTimestamp(vm, self) + durationTotalSeconds(vm, AS_INSTANCE(args[0]));
    ObjInstance* dateTime = dateTimeObjFromTimestamp(vm, self->obj.klass, timestamp);
    RETURN_OBJ(dateTime);
}

LOX_METHOD(DateTime, __subtract__) {
    ASSERT_ARG_COUNT("DateTime::-(duration)", 1);
    ASSERT_ARG_INSTANCE_OF("DateTime::-(duration)", 0, clox.std.util.Duration);
    ObjInstance* self = AS_INSTANCE(receiver);
    
    double timestamp = dateTimeObjGetTimestamp(vm, self) - durationTotalSeconds(vm, AS_INSTANCE(args[0]));
    ObjInstance* dateTime = dateTimeObjFromTimestamp(vm, self->obj.klass, timestamp);
    RETURN_OBJ(dateTime);
}

LOX_METHOD(DateTimeClass, fromTimestamp) {
    ASSERT_ARG_COUNT("DateTime class::fromTimestamp(timestamp)", 1);
    ASSERT_ARG_TYPE("DateTime class::fromTimestamp(timestamp)", 0, Number);
    RETURN_OBJ(dateTimeObjFromTimestamp(vm, AS_CLASS(receiver), AS_NUMBER(args[0])));
}

LOX_METHOD(DateTimeClass, parse) {
    ASSERT_ARG_COUNT("DateTime class::parse(dateString)", 1);
    ASSERT_ARG_TYPE("DateTime class::parse(dateString)", 0, String);
    ObjClass* self = AS_CLASS(receiver);
    ObjString* dateTimeString = AS_STRING(args[0]);

    int year, month, day, hour, minute, second;
    if (sscanf_s(dateTimeString->chars, "%d-%d-%d %d:%d:%d", &year, &month, &day, &hour, &minute, &second) == 6) {
        ObjInstance* instance = newInstance(vm, self);
        push(vm, OBJ_VAL(instance));
        setObjField(vm, instance, "year", INT_VAL(year));
        setObjField(vm, instance, "month", INT_VAL(month));
        setObjField(vm, instance, "day", INT_VAL(day));
        setObjField(vm, instance, "hour", INT_VAL(hour));
        setObjField(vm, instance, "minute", INT_VAL(minute));
        setObjField(vm, instance, "second", INT_VAL(second));
        pop(vm);
        RETURN_OBJ(instance);
    }
    else THROW_EXCEPTION(clox.std.util.DateFormatException, "Failed to parse DateTime from input string, please make sure the date has format YYYY-MM-DD H:i:s.");
}

LOX_METHOD(Duration, __init__) {
    ASSERT_ARG_COUNT("Duration::__init__(days, hours, minutes, seconds)", 4);
    ASSERT_ARG_TYPE("Duration::__init__(days, hours, minutes, seconds)", 0, Int);
    ASSERT_ARG_TYPE("Duration::__init__(days, hours, minutes, seconds)", 1, Int);
    ASSERT_ARG_TYPE("Duration::__init__(days, hours, minutes, seconds)", 2, Int);
    ASSERT_ARG_TYPE("Duration::__init__(days, hours, minutes, seconds)", 3, Int);

    int days = AS_INT(args[0]);
    int hours = AS_INT(args[1]);
    int minutes = AS_INT(args[2]);
    int seconds = AS_INT(args[3]);

    if (days < 0) THROW_EXCEPTION_FMT(clox.std.lang.IllegalArgumentException, "method Duration::__init__(days, hours, minutes, seconds) expects argument 1 to be a non negative integer but got %d.", days);
    if (hours < 0) THROW_EXCEPTION_FMT(clox.std.lang.IllegalArgumentException, "method Duration::__init__(days, hours, minutes, seconds) expects argument 2 to be a non negative integer but got %d.", hours);
    if (minutes < 0) THROW_EXCEPTION_FMT(clox.std.lang.IllegalArgumentException, "method Duration::__init__(days, hours, minutes, seconds) expects argument 3 to be a non negative integer but got %d.", minutes);
    if (seconds < 0) THROW_EXCEPTION_FMT(clox.std.lang.IllegalArgumentException, "method Duration::__init__(days, hours, minutes, seconds) expects argument 4 to be a non negative integer but got %d.", seconds);

    ObjInstance* self = AS_INSTANCE(receiver);
    int duration[4];
    durationFromArgs(duration, args);
    durationObjInit(vm, duration, self);
    RETURN_OBJ(receiver);
}

LOX_METHOD(Duration, compareTo) {
    ASSERT_ARG_COUNT("Duration::compareTo(duration)", 1);
    ASSERT_ARG_INSTANCE_OF("Duration::compareTo(duration)", 0, clox.std.util.Duration);
    double totalSeconds = durationTotalSeconds(vm, AS_INSTANCE(receiver));
    double totalSeconds2 = durationTotalSeconds(vm, AS_INSTANCE(args[0]));

    if (totalSeconds > totalSeconds2) RETURN_INT(1);
    else if (totalSeconds < totalSeconds2) RETURN_INT(-1);
    else RETURN_INT(0);
}

LOX_METHOD(Duration, getTotalSeconds) {
    ASSERT_ARG_COUNT("Duration::getTotalSeconds()", 0);
    RETURN_NUMBER(durationTotalSeconds(vm, AS_INSTANCE(receiver)));
}

LOX_METHOD(Duration, toString) {
    ASSERT_ARG_COUNT("Duration::toString()", 0);
    ObjInstance* self = AS_INSTANCE(receiver);
    Value days = getObjField(vm, self, "days");
    Value hours = getObjField(vm, self, "hours");
    Value minutes = getObjField(vm, self, "minutes");
    Value seconds = getObjField(vm, self, "seconds");
    RETURN_STRING_FMT("%d days, %02d hours, %02d minutes, %02d seconds", AS_INT(days), AS_INT(hours), AS_INT(minutes), AS_INT(seconds));
}

LOX_METHOD(Duration, __equal__) {
    ASSERT_ARG_COUNT("Duration::==(duration)", 1);
    ASSERT_ARG_INSTANCE_OF("Duration::==(duration)", 0, clox.std.util.Duration);   
    RETURN_BOOL(durationTotalSeconds(vm, AS_INSTANCE(receiver)) == durationTotalSeconds(vm, AS_INSTANCE(args[0])));
}

LOX_METHOD(Duration, __greater__) {
    ASSERT_ARG_COUNT("Duration::>(duration)", 1);
    ASSERT_ARG_INSTANCE_OF("Duration::>(duration)", 0, clox.std.util.Duration);
    RETURN_BOOL(durationTotalSeconds(vm, AS_INSTANCE(receiver)) > durationTotalSeconds(vm, AS_INSTANCE(args[0])));
}

LOX_METHOD(Duration, __less__) {
    ASSERT_ARG_COUNT("Duration::<(duration)", 1);
    ASSERT_ARG_INSTANCE_OF("Duration::<(duration)", 0, clox.std.util.Duration);
    RETURN_BOOL(durationTotalSeconds(vm, AS_INSTANCE(receiver)) < durationTotalSeconds(vm, AS_INSTANCE(args[0])));
}

LOX_METHOD(Duration, __add__) {
    ASSERT_ARG_COUNT("Duration::+(duration)", 1);
    ASSERT_ARG_INSTANCE_OF("Duration::+(duration)", 0, clox.std.util.Duration);
    ObjInstance* self = AS_INSTANCE(receiver);
    
    int duration[4];
    durationFromSeconds(duration, durationTotalSeconds(vm, self) + durationTotalSeconds(vm, AS_INSTANCE(args[0])));
    ObjInstance* object = newInstance(vm, self->obj.klass);
    push(vm, OBJ_VAL(object));
    
    durationObjInit(vm, duration, object);
    pop(vm);
    RETURN_OBJ(object);
}

LOX_METHOD(Duration, __subtract__) {
    ASSERT_ARG_COUNT("Duration::-(duration)", 1);
    ASSERT_ARG_INSTANCE_OF("Duration::-(duration)", 0, clox.std.util.Duration);
    ObjInstance* self = AS_INSTANCE(receiver);
    int duration[4];

    durationFromSeconds(duration, durationTotalSeconds(vm, self) - durationTotalSeconds(vm, AS_INSTANCE(args[0])));
    ObjInstance* object = newInstance(vm, self->obj.klass);
    push(vm, OBJ_VAL(object));
    durationObjInit(vm, duration, object);
    pop(vm);
    RETURN_OBJ(object);
}

LOX_METHOD(DurationClass, ofDays) {
    ASSERT_ARG_COUNT("Duration class::ofDays(days)", 1);
    ASSERT_ARG_TYPE("Duration class::ofDays(days)", 0, Int);
    int days = AS_INT(args[0]);
    if (days < 0) THROW_EXCEPTION_FMT(clox.std.lang.IllegalArgumentException, "Method Duration class::ofDays(days) expects argument 1 to be a non negative integer but got %d.", days);

    ObjClass* self = AS_CLASS(receiver);
    ObjInstance* instance = newInstance(vm, self);
    push(vm, OBJ_VAL(instance));

    int duration[4] = { days, 0, 0, 0 };
    durationObjInit(vm, duration, instance);
    pop(vm);
    RETURN_OBJ(instance);
}

LOX_METHOD(DurationClass, ofHours) {
    ASSERT_ARG_COUNT("Duration class::ofHours(hours)", 1);
    ASSERT_ARG_TYPE("Duration class::ofHours(hours)", 0, Int);
    int hours = AS_INT(args[0]);
    if (hours < 0) THROW_EXCEPTION_FMT(clox.std.lang.IllegalArgumentException, "Method Duration class::ofHours(hours) expects argument 1 to be a non negative integer but got %d.", hours);

    ObjClass* self = AS_CLASS(receiver);
    ObjInstance* instance = newInstance(vm, self);
    push(vm, OBJ_VAL(instance));
    
    int duration[4] = { 0, hours, 0, 0 };
    durationObjInit(vm, duration, instance);
    pop(vm);
    RETURN_OBJ(instance);
}

LOX_METHOD(DurationClass, ofMinutes) {
    ASSERT_ARG_COUNT("Duration class::ofMinutes(minutes)", 1);
    ASSERT_ARG_TYPE("Duration class::ofMinutes(minutes)", 0, Int);
    int minutes = AS_INT(args[0]);
    if (minutes < 0) THROW_EXCEPTION_FMT(clox.std.lang.IllegalArgumentException, "Method Duration class::ofMinutes(minutes) expects argument 1 to be a non negative integer but got %d.", minutes);
    
    ObjClass* self = AS_CLASS(receiver);
    ObjInstance* instance = newInstance(vm, self);
    push(vm, OBJ_VAL(instance));

    int duration[4] = { 0, 0, minutes, 0 };
    durationObjInit(vm, duration, instance);
    pop(vm);
    RETURN_OBJ(instance);
}

LOX_METHOD(DurationClass, ofSeconds) {
    ASSERT_ARG_COUNT("Duration class::ofSeconds(seconds)", 1);
    ASSERT_ARG_TYPE("Duration class::ofSeconds(seconds)", 0, Int);
    int seconds = AS_INT(args[0]);
    if (seconds < 0) THROW_EXCEPTION_FMT(clox.std.lang.IllegalArgumentException, "Method Duration class::ofSeconds(seconds) expects argument 1 to be a non negative integer but got %d.", seconds);

    ObjClass* self = AS_CLASS(receiver);
    ObjInstance* instance = newInstance(vm, self);
    push(vm, OBJ_VAL(instance));
    
    int duration[4] = { 0, 0, 0, seconds };
    durationObjInit(vm, duration, instance);
    pop(vm);
    RETURN_OBJ(instance);
}

LOX_METHOD(Promise, __init__) {
    ASSERT_ARG_COUNT("Promise::__init__(executor)", 1);
    ASSERT_ARG_TCALLABLE("Promise::__init__(executor)", 0);
    ObjPromise* self = AS_PROMISE(receiver);
    
    self->executor = args[0];
    promiseExecute(vm, self);
    RETURN_OBJ(self);
}

LOX_METHOD(Promise, catch) {
    ASSERT_ARG_COUNT("Promise::catch(closure)", 1);
    ASSERT_ARG_TCALLABLE("Promise::catch(closure)", 0);
    ObjPromise* self = AS_PROMISE(receiver);
    
    if (self->state == PROMISE_REJECTED) callReentrantMethod(vm, OBJ_VAL(self), args[0], OBJ_VAL(self->exception));
    else self->onCatch = args[0];
    RETURN_OBJ(self);
}

LOX_METHOD(Promise, catchAll) {
    ASSERT_ARG_COUNT("Promise::catchAll(exception)", 1);
    ASSERT_ARG_TYPE("Promise::catchAll(exception)", 0, Exception);
    ObjPromise* self = AS_PROMISE(receiver);
  
    if (self->captures->count == 0) {
        THROW_EXCEPTION(clox.std.lang.UnsupportedOperationException, "Method Promise::catchAll(exception) can only be called internally by Promise class::all(promises).");
    }

    ObjBoundMethod* reject = AS_BOUND_METHOD(promiseLoad(vm, self, "reject"));
    callReentrantMethod(vm, reject->receiver, reject->method, args[0]);
    RETURN_OBJ(self);
}

LOX_METHOD(Promise, finally) {
    ASSERT_ARG_COUNT("Promise::finally(closure)", 1);
    ASSERT_ARG_TCALLABLE("Promise::finally(closure)", 0);
    ObjPromise* self = AS_PROMISE(receiver);
    
    if (self->state == PROMISE_FULFILLED || self->state == PROMISE_REJECTED) callReentrantMethod(vm, OBJ_VAL(self), args[0], self->value);
    else self->onFinally = args[0];
    RETURN_OBJ(self);
}

LOX_METHOD(Promise, fulfill) {
    ASSERT_ARG_COUNT("Promise::fulfill(value)", 1);
    promiseFulfill(vm, AS_PROMISE(receiver), args[0]);
    RETURN_VAL(receiver);
}

LOX_METHOD(Promise, isResolved) {
    ASSERT_ARG_COUNT("Promise::isResolved()", 0);
    ObjPromise* self = AS_PROMISE(receiver);
    RETURN_BOOL(self->state != PROMISE_PENDING);
}

LOX_METHOD(Promise, raceAll) {
    ASSERT_ARG_COUNT("Promise::raceAll(result)", 1);
    ObjPromise* self = AS_PROMISE(receiver);
    if (self->captures->count == 0) {
        THROW_EXCEPTION(clox.std.lang.UnsupportedOperationException, "Method Promise::raceAll(result) can only be called internally by Promise class::race(promises).");
    }

    ObjPromise* racePromise = AS_PROMISE(promiseLoad(vm, self, "racePromise"));
    if (racePromise->state == PROMISE_PENDING) { 
        self->value = args[0];
        self->state = PROMISE_FULFILLED;
        promiseThen(vm, racePromise, args[0]);
    }
    RETURN_NIL;
}

LOX_METHOD(Promise, reject) {
    ASSERT_ARG_COUNT("Promise::reject(exception)", 1);
    ASSERT_ARG_TYPE("Promise::reject(exception)", 0, Exception);
    promiseReject(vm, AS_PROMISE(receiver), args[0]);
    RETURN_NIL;
}

LOX_METHOD(Promise, then) {
    ASSERT_ARG_COUNT("Promise::then(onFulfilled)", 1);
    ASSERT_ARG_TCALLABLE("Promise::then(onFulfilled)", 0);
    ObjPromise* self = AS_PROMISE(receiver);

    if (self->state == PROMISE_FULFILLED) {
        self->value = callReentrantMethod(vm, OBJ_VAL(self), args[0], self->value);
        if (IS_PROMISE(self->value)) RETURN_VAL(self->value);
        else RETURN_OBJ(promiseWithFulfilled(vm, self->value));
    }
    else {
        ObjPromise* thenPromise = promiseWithThen(vm, self);
        Value thenChain = getObjMethod(vm, receiver, "thenChain");
        ObjBoundMethod* thenChainMethod = newBoundMethod(vm, receiver, thenChain);
        
        promiseCapture(vm, self, "thenPromise", OBJ_VAL(thenPromise));
        promiseCapture(vm, self, "onFulfilled", args[0]);
        promisePushHandler(vm, self, OBJ_VAL(thenChainMethod), thenPromise);
        RETURN_OBJ(thenPromise);
    }
}

LOX_METHOD(Promise, thenAll) {
    ASSERT_ARG_COUNT("Promise::thenAll(result)", 1);
    ObjPromise* self = AS_PROMISE(receiver);
    if (self->captures->count == 0) {
        THROW_EXCEPTION(clox.std.lang.UnsupportedOperationException, "Method Promise::thenAll(result) can only be called internally by Promise class::all(promises).");
    }

    ObjArray* promises = AS_ARRAY(promiseLoad(vm, self, "promises"));
    ObjPromise* allPromise = AS_PROMISE(promiseLoad(vm, self, "allPromise"));
    ObjArray* results = AS_ARRAY(promiseLoad(vm, self, "results"));
    
    int remainingCount = AS_INT(promiseLoad(vm, self, "remainingCount"));
    int index = AS_INT(promiseLoad(vm, self, "index"));
    valueArrayPut(vm, &results->elements, index, args[0]);
    remainingCount--;
    
    for (int i = 0; i < promises->elements.count; i++) {
        ObjPromise* promise = AS_PROMISE(promises->elements.values[i]);
        promiseCapture(vm, promise, "remainingCount", INT_VAL(remainingCount));
    }

    if (remainingCount <= 0 && allPromise->state == PROMISE_PENDING) {
        promiseThen(vm, allPromise, OBJ_VAL(results));
    }
    RETURN_OBJ(self);
}

LOX_METHOD(Promise, thenChain) {
    ASSERT_ARG_COUNT("Promise::thenChain(result)", 1);
    ObjPromise* self = AS_PROMISE(receiver);
    if (self->captures->count == 0) {
        THROW_EXCEPTION(clox.std.lang.UnsupportedOperationException, "Method Promise::thenChain(result) can only be called internally by Promise::then(onFulfilled).");
    }

    ObjPromise* thenPromise = AS_PROMISE(promiseLoad(vm, self, "thenPromise"));
    Value onFulfilled = promiseLoad(vm, self, "onFulfilled");
    Value result = callReentrantMethod(vm, OBJ_VAL(thenPromise), onFulfilled, args[0]);

    if (IS_PROMISE(result)) {
        ObjPromise* resultPromise = AS_PROMISE(result);
        Value then = getObjMethod(vm, result, "then");
        Value thenFulfill = getObjMethod(vm, receiver, "thenFulfill");
        ObjBoundMethod* thenFulfillMethod = newBoundMethod(vm, result, thenFulfill);

        promiseCapture(vm, resultPromise, "thenPromise", OBJ_VAL(thenPromise));
        promiseCapture(vm, resultPromise, "onFulfilled", OBJ_VAL(thenFulfillMethod));
        callReentrantMethod(vm, OBJ_VAL(resultPromise), then, OBJ_VAL(thenFulfillMethod));
    }
    else promiseFulfill(vm, thenPromise, result);
    RETURN_NIL;
}

LOX_METHOD(Promise, thenFulfill) {
    ASSERT_ARG_COUNT("Promise::thenFulfill(value)", 1);
    ObjPromise* self = AS_PROMISE(receiver);
    if (self->captures->count == 0) {
        THROW_EXCEPTION(clox.std.lang.UnsupportedOperationException, "Method Promise::thenFulfill(value) can only be called internally by Promise::thenChain(result).");
    }

    ObjPromise* thenPromise = AS_PROMISE(promiseLoad(vm, self, "thenPromise"));
    promiseFulfill(vm, thenPromise, args[0]);
    RETURN_VAL(args[0]);
}

LOX_METHOD(PromiseClass, all) {
    ASSERT_ARG_COUNT("Promise class::all(promises)", 1);
    ASSERT_ARG_TYPE("Promise class::all(promises)", 0, Array);
    RETURN_OBJ(promiseAll(vm, AS_CLASS(receiver), AS_ARRAY(args[0])));
}

LOX_METHOD(PromiseClass, fulfill) {
    ASSERT_ARG_COUNT("Promise class::fulfill(value)", 1);
    ObjClass* klass = AS_CLASS(receiver);
    if (IS_PROMISE(args[0])) RETURN_VAL(args[0]);
    else {
        ObjPromise* promise = newPromise(vm, PROMISE_FULFILLED, args[0], getObjMethod(vm, receiver, "fulfill"));
        promise->obj.klass = klass;
        RETURN_OBJ(promise);
    }
}

LOX_METHOD(PromiseClass, race) {
    ASSERT_ARG_COUNT("Promise class::race(promises)", 1);
    ASSERT_ARG_TYPE("Promise class::race(promises)", 0, Array);
    RETURN_OBJ(promiseRace(vm, AS_CLASS(receiver), AS_ARRAY(args[0])));
}

LOX_METHOD(PromiseClass, reject) {
    ASSERT_ARG_COUNT("Promise class::reject(exception)", 1);
    ASSERT_ARG_TYPE("Promise class::reject(exception)", 0, Exception);
    ObjClass* klass = AS_CLASS(receiver);
    Value reject;
    tableGet(&klass->methods, copyStringPerma(vm, "reject", 6), &reject);

    ObjPromise* promise = newPromise(vm, PROMISE_REJECTED, NIL_VAL, reject);
    promise->obj.klass = klass;
    promise->exception = AS_EXCEPTION(args[0]);
    RETURN_OBJ(promise);
}

LOX_METHOD(Random, __init__) {
    ASSERT_ARG_COUNT("Random::__init__()", 0);
    ObjInstance* self = AS_INSTANCE(receiver);
    uint64_t seed = (uint64_t)time(NULL);
    
    pcg32_seed(seed);
    setObjField(vm, self, "seed", INT_VAL(abs((int)seed)));
    RETURN_OBJ(receiver);
}

LOX_METHOD(Random, getSeed) {
    ASSERT_ARG_COUNT("Random::getSeed()", 0);
    Value seed = getObjField(vm, AS_INSTANCE(receiver), "seed");
    RETURN_VAL(seed);
}

LOX_METHOD(Random, nextBool) {
    ASSERT_ARG_COUNT("Random::nextBool()", 0);
    RETURN_BOOL(pcg32_random_bool());
}

LOX_METHOD(Random, nextFloat) {
    ASSERT_ARG_COUNT("Random::nextFloat()", 0);
    RETURN_NUMBER(pcg32_random_double());
}

LOX_METHOD(Random, nextInt) {
    ASSERT_ARG_COUNT("Random::nextInt()", 0);
    RETURN_INT((int)pcg32_random_int());
}

LOX_METHOD(Random, nextIntBounded) {
    ASSERT_ARG_COUNT("Random::nextIntBounded(bound)", 1);
    ASSERT_ARG_TYPE("Random::nextIntBounded(bound)", 0, Int);
    int bound = AS_INT(args[0]);

    if (bound < 0) {
        THROW_EXCEPTION_FMT(clox.std.lang.IllegalArgumentException, "method Random::nextIntBounded(bound) expects argument 1 to be a non negative integer but got %d.", bound);
    }
    
    uint32_t value = pcg32_random_int_bounded((uint32_t)AS_INT(args[0]));
    RETURN_INT((int)value);
}

LOX_METHOD(Random, setSeed) {
    ASSERT_ARG_COUNT("Random::setSeed(seed)", 1);
    ASSERT_ARG_TYPE("Random::setSeed(seed)", 0, Int);
    int seed = AS_INT(args[0]);
    
    if (seed < 0) {
        THROW_EXCEPTION_FMT(clox.std.lang.IllegalArgumentException, "method Random::setSeed(seed) expects argument 1 to be a non negative integer but got %d.", seed);
    }

    pcg32_seed((uint64_t)AS_INT(args[0]));
    setObjField(vm, AS_INSTANCE(receiver), "seed", args[0]);
    RETURN_NIL;
}

LOX_METHOD(Regex, __init__) {
    ASSERT_ARG_COUNT("Regex::__init__(pattern)", 1);
    ASSERT_ARG_TYPE("Regex::__init__(pattern)", 0, String);
    ObjInstance* self = AS_INSTANCE(receiver);
    setObjField(vm, self, "pattern", args[0]);
    RETURN_OBJ(self);
}

LOX_METHOD(Regex, match) {
    ASSERT_ARG_COUNT("Regex::match(string)", 1);
    ASSERT_ARG_TYPE("Regex::match(string)", 0, String);
    Value pattern = getObjField(vm, AS_INSTANCE(receiver), "pattern");  
    int length;
    int index = re_match(AS_CSTRING(pattern), AS_CSTRING(args[0]), &length);
    RETURN_BOOL(index != -1);
}

LOX_METHOD(Regex, replace) {
    ASSERT_ARG_COUNT("Regex::replace(original, replacement)", 2);
    ASSERT_ARG_TYPE("Regex::replace(original, replacement)", 0, String);
    ASSERT_ARG_TYPE("Regex::replace(original, replacement)", 1, String);

    Value pattern = getObjField(vm, AS_INSTANCE(receiver), "pattern");
    ObjString* original = AS_STRING(args[0]);
    ObjString* replacement = AS_STRING(args[1]);
    int length;

    int index = re_match(AS_CSTRING(pattern), original->chars, &length);
    if (length == -1) RETURN_OBJ(original);
    ObjString* needle = subString(vm, original, index, index + length);
    RETURN_OBJ(replaceString(vm, original, needle, replacement));
}

LOX_METHOD(Regex, toString) {
    ASSERT_ARG_COUNT("Regex::toString()", 0);
    Value pattern = getObjField(vm, AS_INSTANCE(receiver), "pattern");
    RETURN_OBJ(pattern);
}

LOX_METHOD(Timer, __init__) {
    ASSERT_ARG_COUNT("Timer::__init__(closure, delay, interval)", 3);
    ASSERT_ARG_TCALLABLE("Timer::__init__(closure, delay, interval)", 0);
    ASSERT_ARG_TYPE("Timer::__init__(closure, delay, interval)", 1, Int);
    ASSERT_ARG_TYPE("Timer::__init__(closure, delay, interval)", 2, Int);
    ObjTimer* self = AS_TIMER(receiver);

    TimerData* data = (TimerData*)self->timer->data;
    data->receiver = receiver;
    data->closure = AS_CLOSURE(args[0]);
    data->delay = AS_INT(args[1]);
    data->interval = AS_INT(args[2]);
    RETURN_OBJ(self);
}

LOX_METHOD(Timer, clear) {
    ASSERT_ARG_COUNT("Timer::clear()", 0);
    ObjTimer* self = AS_TIMER(receiver);
    uv_timer_stop(self->timer);
    RETURN_NIL;
}

LOX_METHOD(Timer, isRunning) {
    ASSERT_ARG_COUNT("Timer::isRunning()", 0);
    RETURN_BOOL(AS_TIMER(receiver)->isRunning);
}

LOX_METHOD(Timer, run) {
    ASSERT_ARG_COUNT("Timer::run()", 0);
    ObjTimer* self = AS_TIMER(receiver);
    if (self->isRunning) THROW_EXCEPTION_FMT(clox.std.lang.UnsupportedOperationException, "Timer ID: %d is already running...", self->id);
    else {
        TimerData* data = (TimerData*)self->timer->data;
        uv_timer_init(vm->eventLoop, self->timer);
        uv_timer_start(self->timer, timerRun, data->delay, data->interval);
        self->id = (int)self->timer->start_id;
        RETURN_OBJ(self);
    }
}

LOX_METHOD(Timer, toString) {
    ASSERT_ARG_COUNT("Timer::run()", 0);
    ObjTimer* self = AS_TIMER(receiver);
    TimerData* data = (TimerData*)self->timer->data;
    
    if (data->delay != 0 && data->interval == 0) RETURN_STRING_FMT("Timer: delay after %dms", data->delay);
    if (data->delay == 0 && data->interval != 0) RETURN_STRING_FMT("Timer: interval at %dms", data->interval);
    RETURN_STRING_FMT("Timer: delay after %dms, interval at %dms", data->delay, data->interval);
}

LOX_METHOD(TimerClass, interval) {
    ASSERT_ARG_COUNT("Timer class::interval(closure, interval)", 2);
    ASSERT_ARG_TCALLABLE("Timer class::interval(closure, interval)", 0);
    ASSERT_ARG_TYPE("Timer class::interval(closure, interval)", 1, Int);

    ObjClass* self = AS_CLASS(receiver);
    ObjTimer* timer = newTimer(vm, AS_CLOSURE(args[0]), 0, AS_INT(args[1]));
    TimerData* data = (TimerData*)timer->timer->data;
    timer->obj.klass = self;
    data->receiver = OBJ_VAL(timer);

    uv_timer_init(vm->eventLoop, timer->timer);
    uv_timer_start(timer->timer, timerRun, 0, (uint64_t)data->interval);
    timer->id = (int)timer->timer->start_id;
    RETURN_OBJ(timer);
}

LOX_METHOD(TimerClass, timeout) {
    ASSERT_ARG_COUNT("Timer class::timeout(closure, delay)", 2);
    ASSERT_ARG_TCALLABLE("Timer class::timeout(closure, delay)", 0);
    ASSERT_ARG_TYPE("Timer class::timeout(closure, delay)", 1, Int);

    ObjClass* self = AS_CLASS(receiver);
    ObjTimer* timer = newTimer(vm, AS_CLOSURE(args[0]), AS_INT(args[1]), 0);
    TimerData* data = (TimerData*)timer->timer->data;
    timer->obj.klass = self;
    data->receiver = OBJ_VAL(timer);

    uv_timer_init(vm->eventLoop, timer->timer);
    uv_timer_start(timer->timer, timerRun, (uint64_t)data->delay, 0);
    timer->id = (int)timer->timer->start_id;
    RETURN_OBJ(timer);
}

LOX_METHOD(UUID, __init__) {
    ASSERT_ARG_COUNT("UUID::__init__()", 0);
    ObjInstance* self = AS_INSTANCE(receiver);
    char buffer[UUID4_LEN];

    uuid4_init();
    uuid4_generate(buffer);
    setObjField(vm, self, "buffer", OBJ_VAL(newString(vm, buffer)));
    RETURN_OBJ(self);
}

LOX_METHOD(UUID, toString) {
    ASSERT_ARG_COUNT("UUID::toString()", 0);
    Value buffer = getObjField(vm, AS_INSTANCE(receiver), "buffer");
    RETURN_OBJ(buffer);
}

LOX_METHOD(UUIDClass, generate) {
    ASSERT_ARG_COUNT("UUID class::generate()", 0);
    char buffer[UUID4_LEN];
    uuid4_init();
    uuid4_generate(buffer);
    RETURN_OBJ(newString(vm, buffer));
}

LOX_METHOD(UUIDClass, isUUID) {
    ASSERT_ARG_COUNT("UUID class::isUUID(uuid)", 1);
    ASSERT_ARG_TYPE("UUID class::isUUID(uuid)", 0, String);
    RETURN_BOOL(uuidCheckString(AS_STRING(args[0])));
}

LOX_METHOD(UUIDClass, parse) {
    ASSERT_ARG_COUNT("UUID class::parse(uuid)", 1);
    ASSERT_ARG_TYPE("UUID class::parse(uuid)", 0, String);
    ObjString* uuid = AS_STRING(args[0]);
    if (!uuidCheckString(uuid)) RETURN_NIL;
    else {
        ObjInstance* instance = newInstance(vm, AS_CLASS(receiver));
        setObjField(vm, instance, "buffer", OBJ_VAL(uuid));
        RETURN_OBJ(instance);
    }
}

void registerUtilPackage(VM* vm) {
    ObjNamespace* utilNamespace = getNativeNamespace(vm, "clox.std.util");
    vm->currentNamespace = utilNamespace;

    TypeInfo* placeholderType = declareNativeTypeParameter(vm, "T");
    ObjClass* comparableTrait = getNativeClass(vm, "clox.std.lang.TComparable");
    ObjClass* dateClass = getNativeClass(vm, "clox.std.util.Date");
    ObjClass* dateTimeClass = getNativeClass(vm, "clox.std.util.DateTime");
    ObjClass* durationClass = getNativeClass(vm, "clox.std.util.Duration");
    ObjClass* randomClass = getNativeClass(vm, "clox.std.util.Random");
    ObjClass* regexClass = getNativeClass(vm, "clox.std.util.Regex");
    ObjClass* uuidClass = getNativeClass(vm, "clox.std.util.UUID");

    bindSuperclass(vm, dateClass, vm->objectClass);
    bindTrait(vm, dateClass, comparableTrait);
    DEF_FIELD(dateClass, year, Int, false, INT_VAL(1970));
    DEF_FIELD(dateClass, month, Int, false, INT_VAL(1));
    DEF_FIELD(dateClass, day, Int, false, INT_VAL(1));
    DEF_INTERCEPTOR(dateClass, Date, INTERCEPTOR_INIT, __init__, 3, NATIVE_TYPE(clox.std.util.Date), NATIVE_TYPE(Int), NATIVE_TYPE(Int), NATIVE_TYPE(Int));
    DEF_METHOD(dateClass, Date, compareTo, 1, NATIVE_TYPE(Int), NATIVE_TYPE(TComparable));
    DEF_METHOD(dateClass, Date, diff, 1, NATIVE_TYPE(Number), NATIVE_TYPE(clox.std.util.Date));
    DEF_METHOD(dateClass, Date, getTimestamp, 0, NATIVE_TYPE(Number));
    DEF_METHOD(dateClass, Date, toDateTime, 0, NATIVE_TYPE(clox.std.util.DateTime));
    DEF_METHOD(dateClass, Date, toString, 0, NATIVE_TYPE(String));
    DEF_OPERATOR(dateClass, Date, ==, __equal__, 1, NATIVE_TYPE(Bool), NATIVE_TYPE(Object));
    DEF_OPERATOR(dateClass, Date, >, __greater__, 1, NATIVE_TYPE(Bool), NATIVE_TYPE(TComparable));
    DEF_OPERATOR(dateClass, Date, <, __less__, 1, NATIVE_TYPE(Bool), NATIVE_TYPE(TComparable));
    DEF_OPERATOR(dateClass, Date, +, __add__, 1, NATIVE_TYPE(clox.std.util.Date), NATIVE_TYPE(clox.std.util.Duration));
    DEF_OPERATOR(dateClass, Date, -, __subtract__, 1, NATIVE_TYPE(clox.std.util.Date), NATIVE_TYPE(clox.std.util.Duration));

    ObjClass* dateMetaclass = dateClass->obj.klass;
    DEF_FIELD(dateMetaclass, now, clox.std.util.Date, false, OBJ_VAL(dateObjNow(vm, dateClass)));
    DEF_METHOD(dateMetaclass, DateClass, fromTimestamp, 1, NATIVE_TYPE(clox.std.util.Date), NATIVE_TYPE(Number));
    DEF_METHOD(dateMetaclass, DateClass, parse, 1, NATIVE_TYPE(clox.std.util.Date), NATIVE_TYPE(String));

    bindSuperclass(vm, dateTimeClass, dateClass);
    bindTrait(vm, dateTimeClass, comparableTrait);
    DEF_FIELD(dateTimeClass, hour, Int, false, INT_VAL(0));
    DEF_FIELD(dateTimeClass, minute, Int, false, INT_VAL(0));
    DEF_FIELD(dateTimeClass, second, Int, false, INT_VAL(0));
    DEF_INTERCEPTOR(dateTimeClass, DateTime, INTERCEPTOR_INIT, __init__, 6, NATIVE_TYPE(clox.std.util.DateTime), NATIVE_TYPE(Int), NATIVE_TYPE(Int), NATIVE_TYPE(Int), NATIVE_TYPE(Int), NATIVE_TYPE(Int), NATIVE_TYPE(Int));
    DEF_METHOD(dateTimeClass, DateTime, compareTo, 1, NATIVE_TYPE(Int), NATIVE_TYPE(TComparable));
    DEF_METHOD(dateTimeClass, DateTime, diff, 1, NATIVE_TYPE(Number), NATIVE_TYPE(clox.std.util.Date));
    DEF_METHOD(dateTimeClass, DateTime, getTimestamp, 0, NATIVE_TYPE(Number));
    DEF_METHOD(dateTimeClass, DateTime, toDate, 0, NATIVE_TYPE(clox.std.util.Date));
    DEF_METHOD(dateTimeClass, DateTime, toString, 0, NATIVE_TYPE(String));
    DEF_OPERATOR(dateTimeClass, DateTime, ==, __equal__, 1, NATIVE_TYPE(Bool), NATIVE_TYPE(Object));
    DEF_OPERATOR(dateTimeClass, DateTime, >, __greater__, 1, NATIVE_TYPE(Bool), NATIVE_TYPE(TComparable));
    DEF_OPERATOR(dateTimeClass, DateTime, <, __less__, 1, NATIVE_TYPE(Bool), NATIVE_TYPE(TComparable));
    DEF_OPERATOR(dateTimeClass, DateTime, +, __add__, 1, NATIVE_TYPE(clox.std.util.DateTime), NATIVE_TYPE(clox.std.util.Duration));
    DEF_OPERATOR(dateTimeClass, DateTime, -, __subtract__, 1, NATIVE_TYPE(clox.std.util.DateTime), NATIVE_TYPE(clox.std.util.Duration));

    ObjClass* dateTimeMetaClass = dateTimeClass->obj.klass;
    setClassField(vm, dateTimeClass, "now", OBJ_VAL(dateTimeObjNow(vm, dateTimeClass)));
    DEF_METHOD(dateTimeMetaClass, DateTimeClass, fromTimestamp, 1, NATIVE_TYPE(clox.std.util.DateTime), NATIVE_TYPE(Number));
    DEF_METHOD(dateTimeMetaClass, DateTimeClass, parse, 1, NATIVE_TYPE(clox.std.util.DateTime), NATIVE_TYPE(String));

    bindSuperclass(vm, durationClass, vm->objectClass);
    bindTrait(vm, durationClass, comparableTrait);
    DEF_FIELD(durationClass, days, Int, false, INT_VAL(0));
    DEF_FIELD(durationClass, hours, Int, false, INT_VAL(0));
    DEF_FIELD(durationClass, minutes, Int, false, INT_VAL(0));
    DEF_FIELD(durationClass, seconds, Int, false, INT_VAL(0));
    DEF_INTERCEPTOR(durationClass, Duration, INTERCEPTOR_INIT, __init__, 4, NATIVE_TYPE(clox.std.util.Duration), NATIVE_TYPE(Int), NATIVE_TYPE(Int), NATIVE_TYPE(Int), NATIVE_TYPE(Int));
    DEF_METHOD(durationClass, Duration, compareTo, 1, NATIVE_TYPE(Int), NATIVE_TYPE(TComparable));
    DEF_METHOD(durationClass, Duration, getTotalSeconds, 0, NATIVE_TYPE(Int));
    DEF_METHOD(durationClass, Duration, toString, 0, NATIVE_TYPE(String));
    DEF_OPERATOR(durationClass, Duration, ==, __equal__, 1, NATIVE_TYPE(Bool), NATIVE_TYPE(Object));
    DEF_OPERATOR(durationClass, Duration, >, __greater__, 1, NATIVE_TYPE(Bool), NATIVE_TYPE(TComparable));
    DEF_OPERATOR(durationClass, Duration, <, __less__, 1, NATIVE_TYPE(Bool), NATIVE_TYPE(TComparable));
    DEF_OPERATOR(durationClass, Duration, +, __add__, 1, NATIVE_TYPE(clox.std.util.Duration), NATIVE_TYPE(clox.std.util.Duration));
    DEF_OPERATOR(durationClass, Duration, -, __subtract__, 1, NATIVE_TYPE(clox.std.util.Duration), NATIVE_TYPE(clox.std.util.Duration));

    ObjClass* durationMetaclass = durationClass->obj.klass;
    DEF_METHOD(durationMetaclass, DurationClass, ofDays, 1, NATIVE_TYPE(clox.std.util.Duration), NATIVE_TYPE(Int));
    DEF_METHOD(durationMetaclass, DurationClass, ofHours, 1, NATIVE_TYPE(clox.std.util.Duration), NATIVE_TYPE(Int));
    DEF_METHOD(durationMetaclass, DurationClass, ofMinutes, 1, NATIVE_TYPE(clox.std.util.Duration), NATIVE_TYPE(Int));
    DEF_METHOD(durationMetaclass, DurationClass, ofSeconds, 1, NATIVE_TYPE(clox.std.util.Duration), NATIVE_TYPE(Int));

    bindSuperclass(vm, vm->promiseClass, vm->objectClass);
    vm->promiseClass->classType = OBJ_PROMISE;
    DEF_FIELD(vm->promiseClass, state, Int, false, INT_VAL(0));
    DEF_FIELD(vm->promiseClass, value, T, false, NIL_VAL);
    DEF_FIELD(vm->promiseClass, id, Int, true, INT_VAL(0));
    DEF_INTERCEPTOR(vm->promiseClass, Promise, INTERCEPTOR_INIT, __init__, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE_CALLABLE(NATIVE_TYPE(void), 2, NATIVE_TYPE(TCallable), NATIVE_TYPE(TCallable)));
    DEF_METHOD(vm->promiseClass, Promise, catch, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE_CALLABLE(NATIVE_TYPE(Object), 1, NATIVE_TYPE(Exception)));
    DEF_METHOD(vm->promiseClass, Promise, catchAll, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE(TCallable));
    DEF_METHOD(vm->promiseClass, Promise, finally, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE_CALLABLE(NATIVE_TYPE(Object), 1, NATIVE_TYPE(void)));
    DEF_METHOD(vm->promiseClass, Promise, fulfill, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE(TCallable));
    DEF_METHOD(vm->promiseClass, Promise, isResolved, 0, NATIVE_TYPE(Bool));
    DEF_METHOD(vm->promiseClass, Promise, raceAll, 1, NATIVE_TYPE(void), NATIVE_TYPE(TCallable));
    DEF_METHOD(vm->promiseClass, Promise, reject, 1, NATIVE_TYPE(void), NATIVE_TYPE(Exception));
    DEF_METHOD(vm->promiseClass, Promise, then, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE_CALLABLE(NATIVE_TYPE(Object), 1, NATIVE_TYPE(Object)));
    DEF_METHOD(vm->promiseClass, Promise, thenAll, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE(Object));
    DEF_METHOD(vm->promiseClass, Promise, thenChain, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE(Object));
    DEF_METHOD(vm->promiseClass, Promise, thenFulfill, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE(Object));

    ObjClass* promiseMetaclass = vm->promiseClass->obj.klass;
    DEF_FIELD(promiseMetaclass, statePending, Int, false, INT_VAL(PROMISE_PENDING));
    DEF_FIELD(promiseMetaclass, stateFulfilled, Int, false, INT_VAL(PROMISE_FULFILLED));
    DEF_FIELD(promiseMetaclass, stateRejected, Int, false, INT_VAL(PROMISE_REJECTED));
    DEF_METHOD(promiseMetaclass, PromiseClass, all, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE_GENERIC(clox.std.collection.Array, 1, NATIVE_TYPE(clox.std.util.Promise)));
    DEF_METHOD(promiseMetaclass, PromiseClass, fulfill, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE(Object));
    DEF_METHOD(promiseMetaclass, PromiseClass, race, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE_GENERIC(clox.std.collection.Array, 1, NATIVE_TYPE(clox.std.util.Promise)));
    DEF_METHOD(promiseMetaclass, PromiseClass, reject, 1, NATIVE_TYPE(clox.std.util.Promise), NATIVE_TYPE(Exception));

    bindSuperclass(vm, randomClass, vm->objectClass);
    DEF_FIELD(randomClass, seed, Int, true, INT_VAL(0));
    DEF_INTERCEPTOR(randomClass, Random, INTERCEPTOR_INIT, __init__, 0, NATIVE_TYPE(clox.std.util.Random));
    DEF_METHOD(randomClass, Random, getSeed, 0, NATIVE_TYPE(Int));
    DEF_METHOD(randomClass, Random, nextBool, 0, NATIVE_TYPE(Bool));
    DEF_METHOD(randomClass, Random, nextFloat, 0, NATIVE_TYPE(Float));
    DEF_METHOD(randomClass, Random, nextInt, 0, NATIVE_TYPE(Int));
    DEF_METHOD(randomClass, Random, nextIntBounded, 1, NATIVE_TYPE(Int), NATIVE_TYPE(Int));
    DEF_METHOD(randomClass, Random, setSeed, 1, NATIVE_TYPE(void), NATIVE_TYPE(Int));

    bindSuperclass(vm, regexClass, vm->objectClass);
    DEF_FIELD(regexClass, pattern, String, false, OBJ_VAL(emptyString(vm)));
    DEF_INTERCEPTOR(regexClass, Regex, INTERCEPTOR_INIT, __init__, 1, NATIVE_TYPE(clox.std.util.Regex), NATIVE_TYPE(String));
    DEF_METHOD(regexClass, Regex, match, 1, NATIVE_TYPE(Bool), NATIVE_TYPE(String));
    DEF_METHOD(regexClass, Regex, replace, 2, NATIVE_TYPE(String), NATIVE_TYPE(String), NATIVE_TYPE(String));
    DEF_METHOD(regexClass, Regex, toString, 0, NATIVE_TYPE(String));

    bindSuperclass(vm, vm->timerClass, vm->objectClass);
    vm->timerClass->classType = OBJ_TIMER;
    DEF_FIELD(vm->timerClass, id, Int, false, INT_VAL(0));
    DEF_FIELD(vm->timerClass, isRunning, Bool, false, FALSE_VAL);
    DEF_INTERCEPTOR(vm->timerClass, Timer, INTERCEPTOR_INIT, __init__, 3, NATIVE_TYPE(clox.std.util.Timer), NATIVE_TYPE(TCallable), NATIVE_TYPE(Int), NATIVE_TYPE(Int));
    DEF_METHOD(vm->timerClass, Timer, clear, 0, NATIVE_TYPE(void));
    DEF_METHOD(vm->timerClass, Timer, isRunning, 0, NATIVE_TYPE(Bool));
    DEF_METHOD(vm->timerClass, Timer, run, 0, NATIVE_TYPE(clox.std.util.Timer));
    DEF_METHOD(vm->timerClass, Timer, toString, 0, NATIVE_TYPE(String));

    ObjClass* timerMetaclass = vm->timerClass->obj.klass;
    DEF_METHOD(timerMetaclass, TimerClass, interval, 2, NATIVE_TYPE(clox.std.util.Timer), NATIVE_TYPE(TCallable), NATIVE_TYPE(Int));
    DEF_METHOD(timerMetaclass, TimerClass, timeout, 2, NATIVE_TYPE(clox.std.util.Timer), NATIVE_TYPE(TCallable), NATIVE_TYPE(Int));

    bindSuperclass(vm, uuidClass, vm->objectClass);
    DEF_FIELD(uuidClass, buffer, String, false, OBJ_VAL(emptyString(vm)));
    DEF_INTERCEPTOR(uuidClass, UUID, INTERCEPTOR_INIT, __init__, 0, NATIVE_TYPE(clox.std.util.UUID));
    DEF_METHOD(uuidClass, UUID, toString, 0, NATIVE_TYPE(String));

    ObjClass* uuidMetaclass = uuidClass->obj.klass;
    DEF_FIELD(uuidMetaclass, length, Int, false, INT_VAL(UUID4_LEN));
    DEF_FIELD(uuidMetaclass, version, Int, false, INT_VAL(4));
    DEF_METHOD(uuidMetaclass, UUIDClass, generate, 0, NATIVE_TYPE(String));
    DEF_METHOD(uuidMetaclass, UUIDClass, isUUID, 1, NATIVE_TYPE(Bool), NATIVE_TYPE(String));
    DEF_METHOD(uuidMetaclass, UUIDClass, parse, 1, NATIVE_TYPE(clox.std.util.UUID), NATIVE_TYPE(String));

    ObjClass* runtimeExceptionClass = getNativeClass(vm, "clox.std.lang.RuntimeException");
    defineNativeException(vm, "DateFormatException", runtimeExceptionClass);

    vm->currentNamespace = vm->rootNamespace;
}