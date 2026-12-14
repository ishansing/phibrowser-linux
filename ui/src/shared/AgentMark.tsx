// Copyright 2026 Phinomenon Inc.
// Licensed under the Apache License, Version 2.0; see the LICENSE file.

import type { AgentImage } from '../bridge/agent-images';
import './agent-mark.css';

/**
 * An agent's brand image, tinted with the text colour around it. The place it is
 * drawn in gives it its size.
 */
export function AgentMark({ image }: { readonly image: AgentImage }) {
  return <span className="agent-mark" data-agent-image={image} aria-hidden="true" />;
}
