// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

// Mac IconPickerMetrics (IconPicker.swift:521-523): the grid padded 8, cells of 26.
const GRID_PADDING = 8;
const CELL = 26;

/**
 * The columns of a chooser `width` wide (Mac IconPicker.swift:149-168, with a
 * width given): as many cells of 26 as the width less the grid's 8 on each
 * side holds, the columns then sharing what is left; at least one.
 */
export function chooserColumns(width: number): number {
  return Math.max(1, Math.floor((width - 2 * GRID_PADDING) / CELL));
}
