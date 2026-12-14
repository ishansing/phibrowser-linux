// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import { t } from './i18n';

/** Mac SetNameViewController.validateUserName (:216-231) and the client's CheckNickname. */
export const MAX_NICKNAME_LENGTH = 100;

export type NicknameProblem = 'empty' | 'tooLong';

/**
 * `undefined` for a name the step may send. Empty means empty after trimming
 * spaces and tabs (Mac `.whitespaces`, minus the other Unicode spaces); too long counts characters of the name as
 * typed (code points, as the client does).
 */
export function checkNickname(name: string): NicknameProblem | undefined {
  if (name.replace(/^[ \t]+/, '') === '') return 'empty';
  return Array.from(name).length > MAX_NICKNAME_LENGTH ? 'tooLong' : undefined;
}

export function nicknameProblemText(problem: NicknameProblem): string {
  return problem === 'empty'
    ? t('oobe.setName.promptForEmpty')
    : t('oobe.setName.promptForTooLong');
}
