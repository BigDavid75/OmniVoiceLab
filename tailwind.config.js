/** @type {import('tailwindcss').Config} */
export default {
  content: ['./index.html', './src/**/*.{ts,tsx}'],
  theme: {
    extend: {
      colors: {
        chassis: '#12151B',
        panel: '#1A1E26',
        panel2: '#20252F',
        edge: '#2B313D',
        ink: '#C9D1DC',
        dim: '#7D8796',
        neon: {
          cyan: '#3EE6D6',
          blue: '#3AA8FF',
          purple: '#C455F5',
          magenta: '#E254C8',
          amber: '#F5B43A',
          teal: '#35D0A8',
          slate: '#8C9BB5',
        },
      },
      fontFamily: {
        sans: ['Inter', 'Roboto', 'system-ui', 'sans-serif'],
        mono: ['"JetBrains Mono"', 'ui-monospace', 'monospace'],
      },
      boxShadow: {
        bezel: 'inset 0 1px 0 rgba(255,255,255,0.06), inset 0 -1px 0 rgba(0,0,0,0.6), 0 8px 24px rgba(0,0,0,0.45)',
        well: 'inset 0 2px 6px rgba(0,0,0,0.65), inset 0 0 0 1px rgba(255,255,255,0.03)',
      },
    },
  },
  plugins: [],
};
