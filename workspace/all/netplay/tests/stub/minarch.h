// What the link engines need of minarch, for the host tests.
#pragma once
char* minarch_getCoreOptionValue(const char* key);
void minarch_setCoreOptionValue(const char* key, const char* value);
void minarch_setCoreOptionValueForSession(const char* key, const char* value);
void minarch_beginOptionsBatch(void);
void minarch_endOptionsBatch(void);
void minarch_forceCoreOptionUpdate(void);
