#!/usr/bin/env python3
"""
OmniVoice Lab - Metamorph AI engine: model definition + ONNX export.

Pipeline (RVC v2 style, 48 kHz):

    audio_16k [1, N] --(ContentVec / HuBERT encoder)--> units [1, T50, 768]     (50 frames/s, hop 320 @ 16 kHz)
    units x2 (nearest) -> [1, T, 768] @ 100 frames/s, f0 [1, T] Hz (computed in C++), spk_embed [1, 256]
        --(TextEncoder768 -> reverse normalising flow -> NSF HiFi-GAN)--> audio_48k [1, T * 480]

Two ONNX graphs are written (the C++ host computes F0 between them), plus voices.json:

    <out>/content_encoder.onnx           input  "audio_16k"  float32 [1, N]
                                         output "units"      float32 [1, T50, 768]
    <out>/voice_decoder[_<voice>].onnx   inputs "units"      float32 [1, T, 768]
                                                "f0"         float32 [1, T]      (Hz, 0 = unvoiced)
                                                "spk_embed"  float32 [1, 256]
                                         output "audio"      float32 [1, T * 480]
    <out>/voices.json                    sample rate, hop, per-voice embedding / decoder file / F0 centre

Weights
-------
* Content encoder: pass --contentvec <HF id or dir> (e.g. "lengyue233/content-vec-best", needs `transformers`)
  or --hubert-ckpt <state_dict.pt> for the built-in HuBERT-base clone. Layer-12 features are exported (as RVC v2).
* Decoder: pass one or more --voice "Name=path/to/rvc_v2_48k.pth[:sid]" (RVC v2 768-dim, NSF, 48 kHz checkpoints;
  the "weight" dict is loaded by name - this module tree mirrors RVC's SynthesizerTrnMs768NSFsid).
* --random-init exports randomly initialised graphs. They are structurally identical and run end-to-end in the
  plug-in, but produce noise - use only to test the integration.

Example
-------
    pip install torch onnx onnxruntime transformers
    python ml/export_model.py --out models --contentvec lengyue233/content-vec-best \
        --voice "Honeyed Soul=weights/honeyed_soul.pth" --voice "Silk Falsetto=weights/silk.pth" --verify
"""
from __future__ import annotations

import argparse
import json
import math
import os
import re
import sys
from typing import Dict, List, Optional, Tuple

import torch
import torch.nn as nn
import torch.nn.functional as F
from torch.nn.utils import remove_weight_norm, weight_norm

# --------------------------------------------------------------------------------------------------
# Constants shared with the C++ host (plugin/Source/ai_engine/ModelConfig.h)
# --------------------------------------------------------------------------------------------------
ENCODER_SR = 16000
ENCODER_HOP = 320            # ContentVec frame hop @16 kHz (50 fps)
UNIT_DIM = 768
FRAME_RATE = 100             # decoder frame rate (units upsampled x2)
OUTPUT_SR = 48000
OUTPUT_HOP = OUTPUT_SR // FRAME_RATE   # 480
SPK_DIM = 256
F0_MIN, F0_MAX = 50.0, 1100.0
UPSAMPLE_RATES = [12, 10, 2, 2]        # product == OUTPUT_HOP
UPSAMPLE_KERNELS = [24, 20, 4, 4]

DEFAULT_VOICES = [  # name, F0 centre (MIDI) - kept in sync with the UI model list
    ("Honeyed Soul", 64), ("Silk Falsetto", 72), ("Gravel Baritone", 50),
    ("Neon Choirboy", 74), ("Velvet Alto", 62), ("Synth Siren", 69),
]


# ==================================================================================================
# 1. Content encoder (HuBERT-base / ContentVec architecture)
# ==================================================================================================
class ConvFeatureExtractor(nn.Module):
    """wav2vec2/HuBERT CNN front-end: 7 conv layers, total stride 320, receptive field 400."""

    def __init__(self):
        super().__init__()
        spec = [(512, 10, 5)] + [(512, 3, 2)] * 4 + [(512, 2, 2)] * 2
        layers = []
        in_ch = 1
        for i, (ch, k, s) in enumerate(spec):
            block = [nn.Conv1d(in_ch, ch, k, stride=s, bias=False)]
            if i == 0:
                block.append(nn.GroupNorm(ch, ch, affine=True))
            block.append(nn.GELU())
            layers.append(nn.Sequential(*block))
            in_ch = ch
        self.conv_layers = nn.ModuleList(layers)

    def forward(self, wav: torch.Tensor) -> torch.Tensor:  # [B, N] -> [B, 512, T]
        x = wav.unsqueeze(1)
        for layer in self.conv_layers:
            x = layer(x)
        return x


class PositionalConvEmbedding(nn.Module):
    def __init__(self, dim: int = 768, kernel: int = 128, groups: int = 16):
        super().__init__()
        self.conv = weight_norm(nn.Conv1d(dim, dim, kernel, padding=kernel // 2, groups=groups), name="weight", dim=2)
        self.kernel = kernel

    def forward(self, x: torch.Tensor) -> torch.Tensor:  # [B, T, C]
        y = self.conv(x.transpose(1, 2))
        if self.kernel % 2 == 0:
            y = y[:, :, :-1]
        return F.gelu(y).transpose(1, 2)


class HubertContentEncoder(nn.Module):
    """HuBERT-base clone (post-norm transformer). Returns the hidden state of `output_layer`."""

    def __init__(self, num_layers: int = 12, output_layer: int = 12):
        super().__init__()
        self.feature_extractor = ConvFeatureExtractor()
        self.feature_layer_norm = nn.LayerNorm(512)
        self.feature_projection = nn.Linear(512, UNIT_DIM)
        self.pos_conv = PositionalConvEmbedding(UNIT_DIM)
        self.layer_norm = nn.LayerNorm(UNIT_DIM)
        layer = nn.TransformerEncoderLayer(UNIT_DIM, 12, 3072, dropout=0.0, activation="gelu", batch_first=True, norm_first=False)
        self.layers = nn.ModuleList([_clone(layer) for _ in range(num_layers)])
        self.output_layer = min(output_layer, num_layers)

    def forward(self, audio_16k: torch.Tensor) -> torch.Tensor:
        x = self.feature_extractor(audio_16k).transpose(1, 2)        # [B, T, 512]
        x = self.feature_projection(self.feature_layer_norm(x))      # [B, T, 768]
        x = self.layer_norm(x + self.pos_conv(x))
        for i, layer in enumerate(self.layers):
            x = layer(x)
            if i + 1 == self.output_layer:
                break
        return x


def _clone(m: nn.Module) -> nn.Module:
    import copy
    return copy.deepcopy(m)


class HFContentVec(nn.Module):
    """Wraps a Hugging Face HubertModel checkpoint (e.g. ContentVec) and returns layer-12 features."""

    def __init__(self, name_or_path: str, output_layer: int = 12):
        super().__init__()
        from transformers import HubertModel  # optional dependency
        self.model = HubertModel.from_pretrained(name_or_path)
        self.model.eval()
        self.output_layer = output_layer

    def forward(self, audio_16k: torch.Tensor) -> torch.Tensor:
        out = self.model(audio_16k, output_hidden_states=True)
        return out.hidden_states[self.output_layer]


# ==================================================================================================
# 2. Decoder: RVC v2 SynthesizerTrnMs768NSFsid (inference path), module names match RVC checkpoints
# ==================================================================================================
class LayerNorm(nn.Module):
    def __init__(self, channels: int, eps: float = 1e-5):
        super().__init__()
        self.eps = eps
        self.gamma = nn.Parameter(torch.ones(channels))
        self.beta = nn.Parameter(torch.zeros(channels))

    def forward(self, x):  # [B, C, T]
        x = x.transpose(1, -1)
        x = F.layer_norm(x, (x.size(-1),), self.gamma, self.beta, self.eps)
        return x.transpose(1, -1)


class MultiHeadAttention(nn.Module):
    """VITS relative-position self-attention (window 10), written with export-friendly dynamic shapes."""

    def __init__(self, channels: int, out_channels: int, n_heads: int, window_size: int = 10):
        super().__init__()
        assert channels % n_heads == 0
        self.n_heads = n_heads
        self.k_channels = channels // n_heads
        self.window_size = window_size
        self.conv_q = nn.Conv1d(channels, channels, 1)
        self.conv_k = nn.Conv1d(channels, channels, 1)
        self.conv_v = nn.Conv1d(channels, channels, 1)
        self.conv_o = nn.Conv1d(channels, out_channels, 1)
        rel_stddev = self.k_channels ** -0.5
        self.emb_rel_k = nn.Parameter(torch.randn(1, window_size * 2 + 1, self.k_channels) * rel_stddev)
        self.emb_rel_v = nn.Parameter(torch.randn(1, window_size * 2 + 1, self.k_channels) * rel_stddev)
        nn.init.xavier_uniform_(self.conv_q.weight)
        nn.init.xavier_uniform_(self.conv_k.weight)
        nn.init.xavier_uniform_(self.conv_v.weight)

    def forward(self, x, c, attn_mask):
        q, k, v = self.conv_q(x), self.conv_k(c), self.conv_v(c)
        b, d, t = k.shape[0], k.shape[1], k.shape[2]
        query = q.view(b, self.n_heads, self.k_channels, t).transpose(2, 3)
        key = k.view(b, self.n_heads, self.k_channels, t).transpose(2, 3)
        value = v.view(b, self.n_heads, self.k_channels, t).transpose(2, 3)

        query = query / math.sqrt(self.k_channels)
        scores = torch.matmul(query, key.transpose(-2, -1))
        rel_k = self._get_relative_embeddings(self.emb_rel_k, t)
        rel_logits = torch.matmul(query, rel_k.unsqueeze(0).transpose(-2, -1))
        scores = scores + self._relative_position_to_absolute_position(rel_logits)
        scores = scores.masked_fill(attn_mask == 0, -1e4)
        p_attn = F.softmax(scores, dim=-1)
        output = torch.matmul(p_attn, value)
        rel_w = self._absolute_position_to_relative_position(p_attn)
        rel_v = self._get_relative_embeddings(self.emb_rel_v, t)
        output = output + torch.matmul(rel_w, rel_v.unsqueeze(0))
        output = output.transpose(2, 3).reshape(b, d, t)
        return self.conv_o(output)

    def _get_relative_embeddings(self, emb, length):
        # pad by `length` on both sides then take the 2*length-1 centred window (always in range)
        padded = F.pad(emb, (0, 0, length, length))
        start = self.window_size + 1
        return padded[:, start:start + 2 * length - 1]

    @staticmethod
    def _relative_position_to_absolute_position(x):
        b, h, length = x.shape[0], x.shape[1], x.shape[2]
        x = F.pad(x, (0, 1))
        x_flat = x.reshape(b, h, length * 2 * length)
        x_flat = F.pad(x_flat, (0, length - 1))
        return x_flat.reshape(b, h, length + 1, 2 * length - 1)[:, :, :length, length - 1:]

    @staticmethod
    def _absolute_position_to_relative_position(x):
        b, h, length = x.shape[0], x.shape[1], x.shape[2]
        x = F.pad(x, (0, length - 1))
        x_flat = x.reshape(b, h, length * length + length * (length - 1))
        x_flat = F.pad(x_flat, (length, 0))
        return x_flat.reshape(b, h, length, 2 * length)[:, :, :, 1:]


class FFN(nn.Module):
    def __init__(self, in_ch, out_ch, filter_ch, kernel):
        super().__init__()
        self.kernel = kernel
        self.conv_1 = nn.Conv1d(in_ch, filter_ch, kernel)
        self.conv_2 = nn.Conv1d(filter_ch, out_ch, kernel)

    def _pad(self, x):
        return F.pad(x, ((self.kernel - 1) // 2, self.kernel // 2))

    def forward(self, x, x_mask):
        x = self.conv_1(self._pad(x * x_mask))
        x = torch.relu(x)
        x = self.conv_2(self._pad(x * x_mask))
        return x * x_mask


class AttnEncoder(nn.Module):
    def __init__(self, hidden, filter_ch, n_heads, n_layers, kernel, window_size=10):
        super().__init__()
        self.attn_layers = nn.ModuleList([MultiHeadAttention(hidden, hidden, n_heads, window_size) for _ in range(n_layers)])
        self.norm_layers_1 = nn.ModuleList([LayerNorm(hidden) for _ in range(n_layers)])
        self.ffn_layers = nn.ModuleList([FFN(hidden, hidden, filter_ch, kernel) for _ in range(n_layers)])
        self.norm_layers_2 = nn.ModuleList([LayerNorm(hidden) for _ in range(n_layers)])

    def forward(self, x, x_mask):
        attn_mask = x_mask.unsqueeze(2) * x_mask.unsqueeze(-1)
        x = x * x_mask
        for attn, n1, ffn, n2 in zip(self.attn_layers, self.norm_layers_1, self.ffn_layers, self.norm_layers_2):
            x = n1(x + attn(x, x, attn_mask))
            x = n2(x + ffn(x, x_mask))
        return x * x_mask


class TextEncoder768(nn.Module):
    """enc_p: content units + coarse pitch -> prior mean / log-scale."""

    def __init__(self, out_ch=192, hidden=192, filter_ch=768, n_heads=2, n_layers=6, kernel=3):
        super().__init__()
        self.out_channels = out_ch
        self.hidden_channels = hidden
        self.emb_phone = nn.Linear(UNIT_DIM, hidden)
        self.emb_pitch = nn.Embedding(256, hidden)
        self.lrelu = nn.LeakyReLU(0.1)
        self.encoder = AttnEncoder(hidden, filter_ch, n_heads, n_layers, kernel)
        self.proj = nn.Conv1d(hidden, out_ch * 2, 1)

    def forward(self, phone, pitch, x_mask):
        x = (self.emb_phone(phone) + self.emb_pitch(pitch)) * math.sqrt(self.hidden_channels)
        x = self.lrelu(x).transpose(1, 2)                               # [B, H, T]
        x = self.encoder(x * x_mask, x_mask)
        stats = self.proj(x) * x_mask
        m, logs = torch.split(stats, self.out_channels, dim=1)
        return m, logs


class WN(nn.Module):
    def __init__(self, hidden, kernel, dilation_rate, n_layers, gin):
        super().__init__()
        self.hidden = hidden
        self.n_layers = n_layers
        self.in_layers = nn.ModuleList()
        self.res_skip_layers = nn.ModuleList()
        self.cond_layer = weight_norm(nn.Conv1d(gin, 2 * hidden * n_layers, 1), name="weight")
        for i in range(n_layers):
            d = dilation_rate ** i
            pad = (kernel * d - d) // 2
            self.in_layers.append(weight_norm(nn.Conv1d(hidden, 2 * hidden, kernel, dilation=d, padding=pad), name="weight"))
            rs = 2 * hidden if i < n_layers - 1 else hidden
            self.res_skip_layers.append(weight_norm(nn.Conv1d(hidden, rs, 1), name="weight"))

    def forward(self, x, x_mask, g):
        output = torch.zeros_like(x)
        g = self.cond_layer(g)
        h = self.hidden
        for i in range(self.n_layers):
            x_in = self.in_layers[i](x)
            g_l = g[:, i * 2 * h:(i + 1) * 2 * h, :]
            in_act = x_in + g_l
            acts = torch.tanh(in_act[:, :h]) * torch.sigmoid(in_act[:, h:])
            res_skip = self.res_skip_layers[i](acts)
            if i < self.n_layers - 1:
                x = (x + res_skip[:, :h]) * x_mask
                output = output + res_skip[:, h:]
            else:
                output = output + res_skip
        return output * x_mask

    def remove_weight_norm(self):
        remove_weight_norm(self.cond_layer)
        for l in self.in_layers:
            remove_weight_norm(l)
        for l in self.res_skip_layers:
            remove_weight_norm(l)


class ResidualCouplingLayer(nn.Module):
    def __init__(self, channels, hidden, kernel, dilation_rate, n_layers, gin):
        super().__init__()
        self.half = channels // 2
        self.pre = nn.Conv1d(self.half, hidden, 1)
        self.enc = WN(hidden, kernel, dilation_rate, n_layers, gin)
        self.post = nn.Conv1d(hidden, self.half, 1)   # mean_only=True
        self.post.weight.data.zero_()
        self.post.bias.data.zero_()

    def reverse(self, x, x_mask, g):
        x0, x1 = x[:, :self.half], x[:, self.half:]
        h = self.pre(x0) * x_mask
        h = self.enc(h, x_mask, g)
        m = self.post(h) * x_mask
        x1 = (x1 - m) * x_mask
        return torch.cat([x0, x1], dim=1)


class Flip(nn.Module):
    def reverse(self, x, x_mask, g):
        return torch.flip(x, [1])


class ResidualCouplingBlock(nn.Module):
    def __init__(self, channels=192, hidden=192, kernel=5, dilation_rate=1, n_layers=3, n_flows=4, gin=SPK_DIM):
        super().__init__()
        self.flows = nn.ModuleList()
        for _ in range(n_flows):
            self.flows.append(ResidualCouplingLayer(channels, hidden, kernel, dilation_rate, n_layers, gin))
            self.flows.append(Flip())

    def reverse(self, x, x_mask, g):
        for flow in reversed(self.flows):
            x = flow.reverse(x, x_mask, g)
        return x


class SourceModuleHnNSF(nn.Module):
    """Neural-source-filter excitation: harmonic sine from F0 + noise, merged by a linear layer."""

    def __init__(self, sampling_rate=OUTPUT_SR, harmonic_num=0, sine_amp=0.1, noise_std=0.003):
        super().__init__()
        self.sr = sampling_rate
        self.harmonics = harmonic_num + 1
        self.sine_amp = sine_amp
        self.noise_std = noise_std
        self.l_linear = nn.Linear(self.harmonics, 1)
        self.l_tanh = nn.Tanh()

    def forward(self, f0, hop: int):
        # f0: [B, T] Hz -> phase built per frame (frame start via cumsum at frame rate, intra-frame ramp),
        # which keeps float32 precision bounded for long renders.
        mult = torch.arange(1, self.harmonics + 1, dtype=f0.dtype, device=f0.device)
        rad = (f0.unsqueeze(-1) * mult) / self.sr                               # [B, T, H] cycles/sample
        frame_inc = rad * hop
        start = torch.remainder(torch.cumsum(frame_inc, dim=1) - frame_inc, 1.0)  # [B, T, H]
        ramp = torch.arange(hop, dtype=f0.dtype, device=f0.device).view(1, 1, hop, 1)
        phase = start.unsqueeze(2) + rad.unsqueeze(2) * ramp                       # [B, T, hop, H]
        b, t = f0.shape[0], f0.shape[1]
        phase = phase.reshape(b, t * hop, self.harmonics)
        sines = torch.sin(2 * math.pi * phase) * self.sine_amp
        uv = (f0 > 0).to(f0.dtype).unsqueeze(-1).repeat_interleave(hop, dim=1)   # [B, N, 1]
        noise_amp = uv * self.noise_std + (1 - uv) * self.sine_amp / 3
        sines = sines * uv + noise_amp * torch.randn_like(sines)
        return self.l_tanh(self.l_linear(sines))                                 # [B, N, 1]


class ResBlock1(nn.Module):
    def __init__(self, ch, kernel=3, dilation=(1, 3, 5)):
        super().__init__()
        self.convs1 = nn.ModuleList([weight_norm(nn.Conv1d(ch, ch, kernel, dilation=d, padding=(kernel * d - d) // 2)) for d in dilation])
        self.convs2 = nn.ModuleList([weight_norm(nn.Conv1d(ch, ch, kernel, dilation=1, padding=(kernel - 1) // 2)) for _ in dilation])

    def forward(self, x):
        for c1, c2 in zip(self.convs1, self.convs2):
            xt = c2(F.leaky_relu(c1(F.leaky_relu(x, 0.1)), 0.1))
            x = xt + x
        return x

    def remove_weight_norm(self):
        for l in list(self.convs1) + list(self.convs2):
            remove_weight_norm(l)


class GeneratorNSF(nn.Module):
    """dec: HiFi-GAN generator with NSF source injection at every upsampling stage."""

    def __init__(self, in_ch=192, initial=512, gin=SPK_DIM,
                 kernels=(3, 7, 11), dilations=((1, 3, 5), (1, 3, 5), (1, 3, 5))):
        super().__init__()
        self.num_kernels = len(kernels)
        self.num_upsamples = len(UPSAMPLE_RATES)
        self.upp = int(math.prod(UPSAMPLE_RATES))
        self.m_source = SourceModuleHnNSF()
        self.conv_pre = nn.Conv1d(in_ch, initial, 7, 1, padding=3)
        self.ups = nn.ModuleList()
        self.noise_convs = nn.ModuleList()
        for i, (u, k) in enumerate(zip(UPSAMPLE_RATES, UPSAMPLE_KERNELS)):
            c_cur = initial // (2 ** (i + 1))
            self.ups.append(weight_norm(nn.ConvTranspose1d(initial // (2 ** i), c_cur, k, u, padding=(k - u) // 2)))
            if i + 1 < len(UPSAMPLE_RATES):
                s = int(math.prod(UPSAMPLE_RATES[i + 1:]))
                self.noise_convs.append(nn.Conv1d(1, c_cur, kernel_size=s * 2, stride=s, padding=s // 2))
            else:
                self.noise_convs.append(nn.Conv1d(1, c_cur, kernel_size=1))
        self.resblocks = nn.ModuleList()
        for i in range(len(self.ups)):
            ch = initial // (2 ** (i + 1))
            for k, d in zip(kernels, dilations):
                self.resblocks.append(ResBlock1(ch, k, d))
        self.conv_post = nn.Conv1d(ch, 1, 7, 1, padding=3, bias=False)
        self.cond = nn.Conv1d(gin, initial, 1)

    def forward(self, x, f0, g):
        har = self.m_source(f0, self.upp).transpose(1, 2)        # [B, 1, N]
        x = self.conv_pre(x) + self.cond(g)
        for i in range(self.num_upsamples):
            x = F.leaky_relu(x, 0.1)
            x = self.ups[i](x)
            x = x + self.noise_convs[i](har)
            xs = None
            for j in range(self.num_kernels):
                r = self.resblocks[i * self.num_kernels + j](x)
                xs = r if xs is None else xs + r
            x = xs / self.num_kernels
        x = F.leaky_relu(x)
        return torch.tanh(self.conv_post(x))

    def remove_weight_norm(self):
        for l in self.ups:
            remove_weight_norm(l)
        for l in self.resblocks:
            l.remove_weight_norm()


class SynthesizerTrnMs768NSFsid(nn.Module):
    def __init__(self, n_speakers: int = 1):
        super().__init__()
        self.enc_p = TextEncoder768()
        self.flow = ResidualCouplingBlock()
        self.dec = GeneratorNSF()
        self.emb_g = nn.Embedding(n_speakers, SPK_DIM)

    def remove_weight_norm(self):
        self.dec.remove_weight_norm()
        for f in self.flow.flows:
            if isinstance(f, ResidualCouplingLayer):
                f.enc.remove_weight_norm()


def coarse_pitch(f0: torch.Tensor) -> torch.Tensor:
    """RVC's 1..255 mel-scale F0 quantisation (0 Hz -> bin 1)."""
    mel_min = 1127.0 * math.log(1 + F0_MIN / 700.0)
    mel_max = 1127.0 * math.log(1 + F0_MAX / 700.0)
    mel = 1127.0 * torch.log(1 + f0 / 700.0)
    mel = torch.where(mel > 0, (mel - mel_min) * 254.0 / (mel_max - mel_min) + 1.0, mel)
    mel = torch.clamp(mel, 1.0, 255.0)
    return torch.round(mel).to(torch.int64)


class VoiceDecoder(nn.Module):
    """Export wrapper: (units, f0, spk_embed) -> 48 kHz audio. Noise scale 0.66666 as in RVC inference."""

    def __init__(self, synth: SynthesizerTrnMs768NSFsid):
        super().__init__()
        self.synth = synth

    def forward(self, units: torch.Tensor, f0: torch.Tensor, spk_embed: torch.Tensor) -> torch.Tensor:
        s = self.synth
        x_mask = torch.ones_like(units[:, :, :1]).transpose(1, 2)              # [B, 1, T]
        g = spk_embed.unsqueeze(-1)                                            # [B, 256, 1]
        m_p, logs_p = s.enc_p(units, coarse_pitch(f0), x_mask)
        z_p = (m_p + torch.exp(logs_p) * torch.randn_like(m_p) * 0.66666) * x_mask
        z = s.flow.reverse(z_p, x_mask, g)
        audio = s.dec(z * x_mask, f0, g)                                       # [B, 1, T*480]
        return audio.squeeze(1)


class ContentEncoderExport(nn.Module):
    def __init__(self, enc: nn.Module):
        super().__init__()
        self.enc = enc

    def forward(self, audio_16k: torch.Tensor) -> torch.Tensor:
        return self.enc(audio_16k)


# ==================================================================================================
# Loading helpers
# ==================================================================================================
def load_rvc_checkpoint(path: str, sid: int) -> Tuple[SynthesizerTrnMs768NSFsid, torch.Tensor]:
    ckpt = torch.load(path, map_location="cpu", weights_only=False)
    state = ckpt.get("weight", ckpt)
    cfg = ckpt.get("config")
    if cfg is not None and int(cfg[-1]) != OUTPUT_SR:
        raise SystemExit(f"{path}: checkpoint is {cfg[-1]} Hz; this exporter expects RVC v2 48 kHz models")
    if ckpt.get("version", "v2") != "v2" or ckpt.get("f0", 1) != 1:
        raise SystemExit(f"{path}: need an RVC v2 checkpoint with pitch guidance (f0=1)")
    state = {k: v for k, v in state.items() if not k.startswith("enc_q.")}   # posterior encoder: training only
    n_spk = state["emb_g.weight"].shape[0]
    synth = SynthesizerTrnMs768NSFsid(n_speakers=n_spk)
    missing, unexpected = synth.load_state_dict(state, strict=False)
    missing = [k for k in missing if not k.startswith("dec.m_source")]
    if missing or unexpected:
        raise SystemExit(f"{path}: checkpoint layout mismatch\n  missing={missing[:8]}\n  unexpected={unexpected[:8]}")
    if not 0 <= sid < n_spk:
        raise SystemExit(f"{path}: speaker id {sid} out of range (n_speakers={n_spk})")
    return synth, state["emb_g.weight"][sid].clone()


def slug(name: str) -> str:
    return re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_")


def export_onnx(model: nn.Module, args: tuple, path: str, input_names: List[str], output_names: List[str],
                dynamic_axes: Dict[str, Dict[int, str]], opset: int):
    model.eval()
    with torch.no_grad():
        torch.onnx.export(model, args, path, input_names=input_names, output_names=output_names,
                          dynamic_axes=dynamic_axes, opset_version=opset, do_constant_folding=True)
    import onnx
    onnx.checker.check_model(onnx.load(path))
    print(f"  wrote {path} ({os.path.getsize(path) / 1e6:.1f} MB)")


def verify(path: str, feeds: Dict[str, torch.Tensor], torch_out: torch.Tensor, stochastic: bool):
    import numpy as np
    import onnxruntime as ort
    sess = ort.InferenceSession(path, providers=["CPUExecutionProvider"])
    out = sess.run(None, {k: v.numpy() for k, v in feeds.items()})[0]
    assert out.shape == tuple(torch_out.shape), f"shape mismatch {out.shape} vs {tuple(torch_out.shape)}"
    if stochastic:
        print(f"  verified {os.path.basename(path)}: shape {out.shape}, finite={bool(np.isfinite(out).all())}")
    else:
        err = float(np.max(np.abs(out - torch_out.numpy())))
        print(f"  verified {os.path.basename(path)}: shape {out.shape}, max |onnx - torch| = {err:.2e}")
        assert err < 1e-3, "ONNX output deviates from PyTorch"


# ==================================================================================================
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default="models", help="output directory")
    ap.add_argument("--contentvec", help="Hugging Face id or local dir of a HubertModel/ContentVec checkpoint")
    ap.add_argument("--hubert-ckpt", help="state_dict .pt for the built-in HubertContentEncoder")
    ap.add_argument("--encoder-layers", type=int, default=12, help="transformer layers for the built-in encoder")
    ap.add_argument("--voice", action="append", default=[], help='"Name=checkpoint.pth[:sid]" (repeatable)')
    ap.add_argument("--random-init", action="store_true", help="export untrained graphs (integration testing only)")
    ap.add_argument("--opset", type=int, default=18)
    ap.add_argument("--verify", action="store_true", help="run the exported graphs with onnxruntime and compare")
    args = ap.parse_args()

    if not (args.random_init or args.voice):
        ap.error("pass --voice Name=ckpt.pth (one or more) or --random-init")
    if not (args.random_init or args.contentvec or args.hubert_ckpt):
        ap.error("pass --contentvec / --hubert-ckpt for real content features, or --random-init")
    os.makedirs(args.out, exist_ok=True)
    torch.manual_seed(0)

    # ---------------- content encoder ----------------
    print("Content encoder")
    if args.contentvec:
        encoder = HFContentVec(args.contentvec)
    else:
        encoder = HubertContentEncoder(num_layers=args.encoder_layers)
        if args.hubert_ckpt:
            encoder.load_state_dict(torch.load(args.hubert_ckpt, map_location="cpu"))
    enc_export = ContentEncoderExport(encoder).eval()
    wav = torch.randn(1, ENCODER_SR * 2) * 0.1                           # example input: [1, N] (2 s @16 kHz)
    enc_path = os.path.join(args.out, "content_encoder.onnx")
    export_onnx(enc_export, (wav,), enc_path, ["audio_16k"], ["units"],
                {"audio_16k": {1: "samples"}, "units": {1: "frames"}}, args.opset)
    if args.verify:
        with torch.no_grad():
            verify(enc_path, {"audio_16k": wav}, enc_export(wav), stochastic=False)

    # ---------------- decoders ----------------
    voices_meta = []
    decoders: List[Tuple[str, Optional[str], int]] = []   # (name, ckpt, sid)
    if args.voice:
        for spec in args.voice:
            name, _, rest = spec.partition("=")
            ckpt, _, sid = rest.partition(":")
            decoders.append((name.strip(), ckpt.strip(), int(sid or 0)))
    else:
        decoders = [(n, None, i) for i, (n, _) in enumerate(DEFAULT_VOICES)]

    centres = dict(DEFAULT_VOICES)
    shared_path = None
    T = 200                                                             # example: 2 s of frames
    units = torch.randn(1, T, UNIT_DIM)                                 # [1, T, 768]
    f0 = torch.full((1, T), 220.0)                                       # [1, T] Hz
    f0[:, 150:] = 0.0                                                    # include an unvoiced tail
    spk = torch.randn(1, SPK_DIM)                                        # [1, 256]

    for name, ckpt, sid in decoders:
        print(f"Decoder: {name}")
        if ckpt:
            synth, embed = load_rvc_checkpoint(ckpt, sid)
            path = os.path.join(args.out, f"voice_decoder_{slug(name)}.onnx")
        else:
            if shared_path is None:
                synth = SynthesizerTrnMs768NSFsid(n_speakers=len(decoders))
            embed = synth.emb_g.weight[sid].detach().clone()
            path = shared_path or os.path.join(args.out, "voice_decoder.onnx")
        if not (shared_path and path == shared_path):
            synth.remove_weight_norm()
            dec = VoiceDecoder(synth).eval()
            export_onnx(dec, (units, f0, spk), path, ["units", "f0", "spk_embed"], ["audio"],
                        {"units": {1: "frames"}, "f0": {1: "frames"}, "audio": {1: "samples"}}, args.opset)
            if args.verify:
                with torch.no_grad():
                    verify(path, {"units": units, "f0": f0, "spk_embed": spk}, dec(units, f0, spk), stochastic=True)
            if not ckpt:
                shared_path = path
        voices_meta.append({
            "name": name,
            "decoder": os.path.basename(path),
            "embedding": [round(float(v), 6) for v in embed.tolist()],
            "f0_center_midi": centres.get(name, 64),
        })

    meta = {
        "format": "omnivoice-rvc-v2",
        "trained": not args.random_init,
        "encoder": "content_encoder.onnx",
        "encoder_sample_rate": ENCODER_SR,
        "encoder_hop": ENCODER_HOP,
        "unit_dim": UNIT_DIM,
        "frame_rate": FRAME_RATE,
        "output_sample_rate": OUTPUT_SR,
        "output_hop": OUTPUT_HOP,
        "spk_dim": SPK_DIM,
        "f0_min": F0_MIN,
        "f0_max": F0_MAX,
        "voices": voices_meta,
    }
    with open(os.path.join(args.out, "voices.json"), "w") as fh:
        json.dump(meta, fh, indent=1)
    print(f"Wrote {os.path.join(args.out, 'voices.json')} with {len(voices_meta)} voice(s)")
    if args.random_init:
        print("NOTE: --random-init graphs are untrained and will output noise. Use real checkpoints for production.")


if __name__ == "__main__":
    sys.exit(main())
