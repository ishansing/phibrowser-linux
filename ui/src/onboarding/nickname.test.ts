// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { describe, expect, it } from 'vitest';
import { checkNickname, nicknameProblemText } from './nickname';

// The same cases as the client's CheckNickname test (client/test/auth_json_unittest.cc):
// both follow Mac SetNameViewController.validateUserName (:216-231).
describe('checkNickname', () => {
  it('takes a name', () => {
    expect(checkNickname('Ann')).toBeUndefined();
  });
  it('refuses an empty name and one of spaces or tabs', () => {
    expect(checkNickname('')).toBe('empty');
    expect(checkNickname('    ')).toBe('empty');
    expect(checkNickname(' \t ')).toBe('empty');
  });
  it('counts characters, not UTF-16 units: 100 are fine, 101 are too long', () => {
    expect(checkNickname('a'.repeat(100))).toBeUndefined();
    expect(checkNickname('a'.repeat(101))).toBe('tooLong');
    expect(checkNickname('\u{1F389}'.repeat(100))).toBeUndefined();
    expect(checkNickname('\u{1F389}'.repeat(101))).toBe('tooLong');
  });
  it('has Mac\u2019s words for both', () => {
    expect(nicknameProblemText('empty')).toBe('Name cannot be empty');
    expect(nicknameProblemText('tooLong')).toBe('Name is too long (maximum 100 characters)');
  });
});
