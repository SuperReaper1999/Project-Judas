// Authored checkpoints can share a lane while using separate steering gains.
export const stops = [
    {name: 'Start', active: false, position: [0, 0, -8], tuning: null},
    {name: 'Checkpoint', active: true, position: [0, 0, -21], tuning: 'guide'},
    {name: 'Dock', active: true, position: [0, 0, -54], tuning: 'parcel'}
];
export const profiles = [
    {id: 'parcel', gains: {spring: 9, drag: 6}},
    {id: 'guide', gains: {spring: 4, drag: 4}}
];

export const controls = {lane: 0, frame: 0};

export const rig = {wheels: ['4021']};
