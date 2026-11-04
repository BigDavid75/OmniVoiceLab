// Picks the audio backend: the native plugin (inside the JUCE WebView) or the Web Audio engine (browser).
import { webEngine } from './engine';
import { PluginBridge } from './pluginBridge';
import type { AudioHost } from './types';

export const isPlugin = typeof window !== 'undefined' && !!window.__JUCE__?.backend;

export const engine: AudioHost & { openAudioSettings?: () => void } = isPlugin ? new PluginBridge(window.__JUCE__!.backend) : webEngine;
